#define _GNU_SOURCE

#include "latency/icmp.h"
#include "common/error.h"
#include "common/arith.h"
#include "common/clock.h"
#include "common/convert.h"
#include "constants/icmp.h"
#include "constants/latency.h"
#include "constants/units.h"

#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <netinet/icmp6.h>
#include <netinet/ip_icmp.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* The request's length: a timestamp request, or an echo request with token and serial. */
static size_t request_bytes(enum icmp_mode mode)
{
	return mode == ICMP_MODE_TIMESTAMP ? ICMP_TIMESTAMP_REQUEST_BYTES : ICMP_ECHO_REQUEST_BYTES;
}

/* The only ICMP type a session accepts. */
static unsigned char reply_type(int family, enum icmp_mode mode)
{
	if (mode == ICMP_MODE_TIMESTAMP)
		return ICMP_TIMESTAMPREPLY;
	return family == AF_INET ? ICMP_ECHOREPLY : ICMP6_ECHO_REPLY;
}

static void put_integer(unsigned char *bytes, uint64_t value, size_t length)
{
	for (size_t index = length; index > 0U; index--) {
		bytes[index - 1U] = (unsigned char)value;
		value >>= 8U;
	}
}

static uint64_t get_integer(const unsigned char *bytes, size_t length)
{
	uint64_t value = 0U;

	for (size_t index = 0U; index < length; index++)
		value = (value << 8U) | bytes[index];
	return value;
}

int icmp_address_parse(struct icmp_address *address, const char *target)
{
	struct sockaddr_in *ipv4;
	struct sockaddr_in6 *ipv6;

	*address = (struct icmp_address){ 0 };
	ipv4 = (struct sockaddr_in *)&address->address;
	if (inet_pton(AF_INET, target, &ipv4->sin_addr) == 1) {
		ipv4->sin_family = AF_INET;
		address->length = sizeof(*ipv4);
		return 0;
	}
	ipv6 = (struct sockaddr_in6 *)&address->address;
	if (inet_pton(AF_INET6, target, &ipv6->sin6_addr) == 1) {
		ipv6->sin6_family = AF_INET6;
		address->length = sizeof(*ipv6);
		return 0;
	}
	return -1;
}

bool icmp_address_equal(const struct icmp_address *first, const struct icmp_address *second)
{
	const struct sockaddr_storage *first_storage = &first->address;
	const struct sockaddr_storage *second_storage = &second->address;

	if (first_storage->ss_family != second_storage->ss_family)
		return false;
	if (first_storage->ss_family == AF_INET) {
		const struct sockaddr_in *a = (const struct sockaddr_in *)first_storage;
		const struct sockaddr_in *b = (const struct sockaddr_in *)second_storage;
		const struct in_addr *a_address = &a->sin_addr;
		const struct in_addr *b_address = &b->sin_addr;

		return a_address->s_addr == b_address->s_addr;
	}
	if (first_storage->ss_family == AF_INET6) {
		const struct sockaddr_in6 *a = (const struct sockaddr_in6 *)first_storage;
		const struct sockaddr_in6 *b = (const struct sockaddr_in6 *)second_storage;

		return a->sin6_scope_id == b->sin6_scope_id &&
		       memcmp(&a->sin6_addr, &b->sin6_addr, sizeof(a->sin6_addr)) == 0;
	}
	return false;
}

uint16_t icmp_checksum(const unsigned char *packet, size_t length)
{
	uint32_t sum = 0U;

	for (size_t index = 0U; index < length; index += 2U)
		sum += ((uint32_t)packet[index] << 8U) |
		       (index + 1U < length ? packet[index + 1U] : 0U);
	while (sum >> 16U)
		sum = (sum & UINT16_MAX) + (sum >> 16U);
	return (uint16_t)~sum;
}

size_t icmp_build(
	unsigned char packet[ICMP_ECHO_REQUEST_BYTES],
	int family,
	enum icmp_mode mode,
	uint16_t identifier,
	uint16_t sequence,
	uint64_t token,
	uint64_t serial,
	uint32_t originate_ms
)
{
	size_t length = request_bytes(mode);

	memset(packet, 0, length);
	packet[0] = mode == ICMP_MODE_TIMESTAMP ?
			    ICMP_TIMESTAMP :
			    (family == AF_INET ? ICMP_ECHO : ICMP6_ECHO_REQUEST);
	put_integer(packet + 4U, identifier, 2U);
	put_integer(packet + 6U, sequence, 2U);
	if (mode == ICMP_MODE_TIMESTAMP) {
		put_integer(packet + 8U, originate_ms, 4U);
	} else {
		put_integer(packet + 8U, token, 8U);
		put_integer(packet + 16U, serial, 8U);
	}
	/* The IPv6 raw socket computes the checksum with its pseudoheader. */
	if (family == AF_INET)
		put_integer(packet + 2U, icmp_checksum(packet, length), 2U);
	return length;
}

bool icmp_parse(
	const unsigned char *packet,
	size_t length,
	int family,
	enum icmp_mode mode,
	uint16_t identifier,
	struct icmp_reply *reply
)
{
	const bool timestamps = mode == ICMP_MODE_TIMESTAMP;
	size_t header_bytes = 0U;
	/* A timestamp reply is as long as its request; an echo reply at least the token. */
	size_t minimum_bytes = timestamps ? request_bytes(mode) : ICMP_ECHO_REPLY_MIN_BYTES;

	/* Raw IPv4 delivers the IP header: version 4, ICMP, whole length, not a fragment. */
	if (family == AF_INET) {
		if (length < IPV4_HEADER_MIN_BYTES || packet[0] >> 4U != 4U ||
		    packet[9] != IPPROTO_ICMP)
			return false;
		header_bytes = (size_t)(packet[0] & 15U) * 4U;
		if (header_bytes < IPV4_HEADER_MIN_BYTES || header_bytes > length ||
		    get_integer(packet + 2U, 2U) != length ||
		    (get_integer(packet + 6U, 2U) & IPV4_FRAGMENT_MASK) != 0U)
			return false;
	} else if (family != AF_INET6 || timestamps) {
		return false;
	}
	packet += header_bytes;
	length -= header_bytes;
	if (length < minimum_bytes || packet[0] != reply_type(family, mode) || packet[1] != 0U ||
	    get_integer(packet + 4U, 2U) != identifier ||
	    (family == AF_INET && icmp_checksum(packet, length) != 0U))
		return false;
	reply->sequence = (uint16_t)get_integer(packet + 6U, 2U);
	if (timestamps) {
		reply->originate_ms = (uint32_t)get_integer(packet + 8U, 4U);
		reply->receive_ms = (uint32_t)get_integer(packet + 12U, 4U);
		reply->transmit_ms = (uint32_t)get_integer(packet + 16U, 4U);
	} else {
		reply->token = get_integer(packet + 8U, 8U);
		reply->serial = get_integer(packet + 16U, 8U);
	}
	return true;
}

/* musl's i386 CMSG_NXTHDR uses a signed alignment mask inside the libc macro. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-conversion"
static struct cmsghdr *next_control(struct msghdr *message, struct cmsghdr *control)
{
	return CMSG_NXTHDR(message, control);
}
#pragma GCC diagnostic pop

/* The first timespec of a SOL_SOCKET control message of this type and data length. */
static bool
control_timestamp(const struct msghdr *message, int type, size_t data_bytes, uint64_t *realtime_us)
{
	struct msghdr copy = *message;
	struct cmsghdr *control;

	if ((message->msg_flags & MSG_CTRUNC) != 0)
		return false;
	for (control = CMSG_FIRSTHDR(&copy); control != NULL;
	     control = next_control(&copy, control)) {
		/* Fixed kernel ABI on i386, x86_64 and arm64, independent of libc time_t. */
		int64_t timestamp[2];

		if (control->cmsg_len < CMSG_LEN(0U) ||
		    control->cmsg_len >
			    copy.msg_controllen - (size_t)((unsigned char *)control -
							   (unsigned char *)copy.msg_control))
			return false;
		if (control->cmsg_level != SOL_SOCKET || control->cmsg_type != type ||
		    control->cmsg_len != CMSG_LEN(data_bytes))
			continue;
		memcpy(timestamp, CMSG_DATA(control), sizeof(timestamp));
		if (timestamp[0] < 0 || timestamp[1] < 0 ||
		    timestamp[1] >= (int64_t)NANOSECONDS_PER_SECOND ||
		    (uint64_t)timestamp[0] > UINT64_MAX / MICROSECONDS_PER_SECOND - 1U)
			return false;
		*realtime_us = (uint64_t)timestamp[0] * MICROSECONDS_PER_SECOND +
			       ns_to_us((uint64_t)timestamp[1]);
		return true;
	}
	return false;
}

bool icmp_timestamp(const struct msghdr *message, uint64_t *realtime_us)
{
	return control_timestamp(
		message,
		SO_TIMESTAMPNS_NEW,
		ICMP_KERNEL_TIMESPEC_BYTES,
		realtime_us
	);
}

bool icmp_send_timestamp(const struct msghdr *message, uint64_t *realtime_us)
{
	return control_timestamp(message, SO_TIMESTAMPING_NEW, ICMP_TIMESTAMPING_BYTES, realtime_us);
}

bool icmp_sent_monotonic(
	uint64_t before_us,
	uint64_t after_us,
	uint64_t after_realtime_us,
	uint64_t stamp_realtime_us,
	uint64_t *sent_us
)
{
	uint64_t age_us;

	/* A stamp from another send, or a clock step, falls outside the call. */
	if (after_us < before_us || stamp_realtime_us > after_realtime_us)
		return false;
	age_us = after_realtime_us - stamp_realtime_us;
	if (age_us > after_us - before_us)
		return false;
	*sent_us = after_us - age_us;
	return true;
}

/* Reads one error-queue entry: -1 when the queue is empty, else 1 for a send stamp, or 0. */
static int read_error_entry(const struct icmp_socket *channel, uint64_t *stamp_realtime_us)
{
	unsigned char data[1];
	union {
		struct cmsghdr alignment;
		unsigned char bytes[ICMP_ERROR_CONTROL_BYTES];
	} ancillary;
	struct iovec vector = { .iov_base = data, .iov_len = sizeof(data) };
	struct msghdr message = { .msg_iov = &vector,
				  .msg_iovlen = 1U,
				  .msg_control = ancillary.bytes,
				  .msg_controllen = sizeof(ancillary.bytes) };

	if (recvmsg(channel->fd, &message, MSG_ERRQUEUE | MSG_DONTWAIT) < 0)
		return -1;
	return icmp_send_timestamp(&message, stamp_realtime_us) ? 1 : 0;
}

void icmp_discard_errors(const struct icmp_socket *channel)
{
	uint64_t stamp_realtime_us;

	for (size_t count = 0U; count < ICMP_ERROR_QUEUE_BATCH; count++)
		if (read_error_entry(channel, &stamp_realtime_us) < 0)
			break;
}

/*
 * Replaces the clock read before sendto() with the kernel's stamp of the request entering
 * the qdisc. sendto() can first run softirq work, such as receiving a download, for up to
 * a millisecond before the request leaves; the stamp excludes that and keeps the time the
 * request then queues in the shaper, as a pinger's own clock does.
 */
static void read_kernel_sent(const struct icmp_socket *channel, uint64_t *sent_us)
{
	uint64_t stamp_realtime_us;
	uint64_t after_us;
	uint64_t after_realtime_us;
	int entry;

	if (!read_clock_us(CLOCK_MONOTONIC, &after_us) ||
	    !read_clock_us(CLOCK_REALTIME, &after_realtime_us))
		return;
	/*
	 * The kernel queued this send's stamp during the call, so the first read normally
	 * finds it. An earlier send's late stamp (a request held for neighbour resolution)
	 * fails the bound and the next entry is tried.
	 */
	for (size_t count = 0U; count < ICMP_ERROR_QUEUE_BATCH; count++) {
		entry = read_error_entry(channel, &stamp_realtime_us);
		if (entry < 0)
			return;
		if (entry > 0 && icmp_sent_monotonic(
					 *sent_us,
					 after_us,
					 after_realtime_us,
					 stamp_realtime_us,
					 sent_us
				 ))
			return;
	}
}

static int socket_filter(int descriptor, int family, uint16_t identifier)
{
	/* Raw IPv4 includes its variable IP header, raw IPv6 starts at ICMPv6. */
	struct sock_filter ipv4[] = {
		BPF_STMT(BPF_LDX | BPF_B | BPF_MSH, 0U),
		BPF_STMT(BPF_LD | BPF_H | BPF_IND, 4U),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, identifier, 0U, 1U),
		BPF_STMT(BPF_RET | BPF_K, UINT32_MAX),
		BPF_STMT(BPF_RET | BPF_K, 0U),
	};
	struct sock_filter ipv6[] = {
		BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 4U),
		BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, identifier, 0U, 1U),
		BPF_STMT(BPF_RET | BPF_K, UINT32_MAX),
		BPF_STMT(BPF_RET | BPF_K, 0U),
	};
	struct sock_fprog program = {
		.len = (unsigned short)(family == AF_INET ? ARRAY_SIZE(ipv4) : ARRAY_SIZE(ipv6)),
		.filter = family == AF_INET ? ipv4 : ipv6,
	};

	return setsockopt(descriptor, SOL_SOCKET, SO_ATTACH_FILTER, &program, sizeof(program));
}

int icmp_open(
	struct icmp_socket *channel,
	int family,
	enum icmp_mode mode,
	const char *interface,
	uint16_t identifier,
	char *error,
	size_t error_size
)
{
	int enabled = 1;
	unsigned int send_flags = ICMP_SEND_TIMESTAMP_FLAGS;
	int fd;

	*channel = (struct icmp_socket){ .fd = -1, .family = family, .identifier = identifier };
	if ((family != AF_INET && family != AF_INET6) ||
	    (family == AF_INET6 && mode == ICMP_MODE_TIMESTAMP))
		return error_set(error, error_size, "invalid ICMP socket family/mode");
	fd =
		socket(family,
		       SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC,
		       family == AF_INET ? IPPROTO_ICMP : IPPROTO_ICMPV6);
	channel->fd = fd;
	if (fd < 0)
		return error_set(
			error,
			error_size,
			"could not open ICMP socket: %s",
			strerror(errno)
		);
	if (setsockopt(
		    fd,
		    SOL_SOCKET,
		    SO_BINDTODEVICE,
		    interface,
		    (socklen_t)(strlen(interface) + 1U)
	    ) != 0) {
		(void)error_set(
			error,
			error_size,
			"could not bind ICMP socket to interface %s: %s",
			interface,
			strerror(errno)
		);
		icmp_close(channel);
		return -1;
	}
	if (socket_filter(fd, family, identifier) != 0)
		goto failed;
	if (family == AF_INET) {
		/* A set bit drops that type: only the expected reply passes. */
		uint32_t filter = ~(UINT32_C(1) << reply_type(family, mode));

		if (setsockopt(fd, SOL_RAW, LINUX_ICMP_FILTER, &filter, sizeof(filter)) != 0)
			goto failed;
	} else {
		struct icmp6_filter filter;

		ICMP6_FILTER_SETBLOCKALL(&filter);
		filter.icmp6_filt[ICMP6_ECHO_REPLY >> 5U] &=
			~(UINT32_C(1) << (ICMP6_ECHO_REPLY & 31U));
		if (setsockopt(fd, IPPROTO_ICMPV6, ICMP6_FILTER, &filter, sizeof(filter)) != 0)
			goto failed;
	}
	channel->timestamp_enabled =
		setsockopt(fd, SOL_SOCKET, SO_TIMESTAMPNS_NEW, &enabled, sizeof(enabled)) == 0;
	channel->send_timestamp_enabled =
		setsockopt(fd, SOL_SOCKET, SO_TIMESTAMPING_NEW, &send_flags, sizeof(send_flags)) ==
		0;
	return 0;
failed:
	(void)error_set(error, error_size, "could not configure ICMP socket: %s", strerror(errno));
	icmp_close(channel);
	return -1;
}

int icmp_set_dscp(struct icmp_socket *channel, uint8_t dscp, char *error, size_t error_size)
{
	/* The low two bits are ECN, left clear. */
	int traffic_class = (int)((unsigned int)dscp << PING_DSCP_SHIFT);
	int set = channel->family == AF_INET ? setsockopt(
						       channel->fd,
						       IPPROTO_IP,
						       IP_TOS,
						       &traffic_class,
						       sizeof(traffic_class)
					       ) :
					       setsockopt(
						       channel->fd,
						       IPPROTO_IPV6,
						       IPV6_TCLASS,
						       &traffic_class,
						       sizeof(traffic_class)
					       );

	if (set != 0)
		return error_set(
			error,
			error_size,
			"could not set the ICMP socket's DSCP: %s",
			strerror(errno)
		);
	return 0;
}

void icmp_close(struct icmp_socket *channel)
{
	if (channel->fd >= 0)
		(void)close(channel->fd);
	channel->fd = -1;
}

int icmp_send(
	const struct icmp_socket *channel,
	const struct icmp_address *address,
	enum icmp_mode mode,
	uint16_t sequence,
	uint64_t token,
	uint64_t serial,
	uint32_t originate_ms,
	uint64_t *sent_us,
	char *error,
	size_t error_size
)
{
	unsigned char packet[ICMP_ECHO_REQUEST_BYTES];
	size_t length = icmp_build(
		packet,
		channel->family,
		mode,
		channel->identifier,
		sequence,
		token,
		serial,
		originate_ms
	);
	ssize_t sent;

	/* Exclude packet preparation and event-loop delay from the measured RTT. */
	if (!read_clock_us(CLOCK_MONOTONIC, sent_us))
		return error_set(error, error_size, "ICMP send clock failed: %s", strerror(errno));
	sent =
		sendto(channel->fd,
		       packet,
		       length,
		       0,
		       (const struct sockaddr *)&address->address,
		       address->length);

	if (sent != (ssize_t)length)
		return error_set(
			error,
			error_size,
			"ICMP send failed: %s",
			sent < 0 ? strerror(errno) : "short datagram"
		);
	if (channel->send_timestamp_enabled)
		read_kernel_sent(channel, sent_us);
	return 0;
}

enum icmp_receive_result icmp_receive(
	const struct icmp_socket *channel,
	enum icmp_mode mode,
	struct icmp_reply *reply,
	char *error,
	size_t error_size
)
{
	unsigned char packet[ICMP_RECEIVE_BYTES];
	union {
		struct cmsghdr alignment;
		/* The receive stamp, and SO_TIMESTAMPING's copy once send stamps are on. */
		unsigned char
			bytes[CMSG_SPACE(ICMP_KERNEL_TIMESPEC_BYTES) +
			      CMSG_SPACE(ICMP_TIMESTAMPING_BYTES)];
	} ancillary;
	struct iovec vector = { .iov_base = packet, .iov_len = sizeof(packet) };
	struct icmp_address *source = &reply->source;
	const struct sockaddr_storage *source_storage = &source->address;
	struct msghdr message;
	ssize_t length;

	*reply = (struct icmp_reply){ 0 };
	message = (struct msghdr){ .msg_name = &source->address,
				   .msg_namelen = sizeof(source->address),
				   .msg_iov = &vector,
				   .msg_iovlen = 1U,
				   .msg_control = ancillary.bytes,
				   .msg_controllen = sizeof(ancillary.bytes) };
	length = recvmsg(channel->fd, &message, MSG_DONTWAIT);
	if (length < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return ICMP_RECEIVE_NONE;
		if (errno == EINTR)
			return ICMP_RECEIVE_IGNORED;
		(void)error_set(error, error_size, "ICMP receive failed: %s", strerror(errno));
		return ICMP_RECEIVE_ERROR;
	}
	if ((message.msg_flags & MSG_TRUNC) != 0 ||
	    !icmp_parse(packet, (size_t)length, channel->family, mode, channel->identifier, reply))
		return ICMP_RECEIVE_IGNORED;
	source->length = message.msg_namelen;
	if (source_storage->ss_family != channel->family)
		return ICMP_RECEIVE_IGNORED;
	reply->kernel_timestamp = icmp_timestamp(&message, &reply->realtime_us);
	if (!reply->kernel_timestamp && !read_clock_us(CLOCK_REALTIME, &reply->realtime_us)) {
		(void)error_set(error, error_size, "ICMP receive clock failed: %s", strerror(errno));
		return ICMP_RECEIVE_ERROR;
	}
	return ICMP_RECEIVE_REPLY;
}
