#define _GNU_SOURCE

/* Simulate multipart replies and interrupted waits using the actual receiver. */
#define poll test_poll
#define nl_recvmsgs_default test_receive
#define nl_send_auto_complete test_send
#define read_clock_us test_clock
#include "platform/netlink.c"
#include "constants/cake.h"
#include "constants/units.h"
#undef poll
#undef nl_recvmsgs_default
#undef nl_send_auto_complete
#undef read_clock_us

#include <assert.h>
#include <linux/pkt_sched.h>
#include <stdio.h>

static uint64_t now_us;
static unsigned int polls;
static bool interrupt_wait;
static bool acknowledge;
static struct response_context *response;
static int send_result;

int test_send(struct nl_sock *socket, struct nl_msg *message)
{
	assert(socket != NULL);
	assert(message != NULL);
	return send_result;
}

bool test_clock(clockid_t clock_identifier, uint64_t *timestamp_us)
{
	assert(clock_identifier == CLOCK_MONOTONIC);
	*timestamp_us = now_us;
	return true;
}

int test_poll(struct pollfd *descriptors, nfds_t count, int timeout_ms)
{
	assert(count == 1U);
	assert(timeout_ms > 0 &&
	       (uint64_t)timeout_ms <= NETLINK_RESPONSE_TIMEOUT_US / MICROSECONDS_PER_MILLISECOND);
	polls++;
	now_us += 600U * MILLISECOND;
	/* Without the shared deadline, a partial reply used to reach this timeout
	 * and return the preceding successful receive result. */
	if (polls >= 3U)
		return 0;
	if (interrupt_wait) {
		errno = EINTR;
		return -1;
	}
	descriptors[0].revents = POLLIN;
	return 1;
}

int test_receive(struct nl_sock *socket)
{
	assert(socket != NULL);
	if (acknowledge)
		return handle_complete_response(NULL, response);
	/* A valid partial dump without NLMSG_DONE. */
	return 0;
}

/* How the kernel answers a request in test_response(). */
enum kernel_reply {
	REPLY_NONE,
	/* A signal interrupts the first wait, then nothing arrives. */
	REPLY_NONE_INTERRUPTED,
	REPLY_ACKNOWLEDGED,
};

static void test_response(enum kernel_reply reply)
{
	bool complete = reply == REPLY_ACKNOWLEDGED;

	struct netlink netlink = { .socket = nl_socket_alloc() };
	struct response_context context = { .request = NETLINK_REQUEST_QDISC_DUMP };
	char error[128] = "";
	int result;

	assert(netlink.socket != NULL);
	now_us = SECOND;
	polls = 0U;
	interrupt_wait = reply == REPLY_NONE_INTERRUPTED;
	acknowledge = complete;
	response = &context;
	result = receive_response(&netlink, &context, error, sizeof(error));
	if (complete) {
		assert(result == 0);
		assert(polls == 1U);
	} else {
		assert(result == -1);
		assert(strstr(error, "timed out") != NULL);
		assert(polls == 2U);
	}
	netlink_close(&netlink);
}

static struct netlink_qdisc_event received;

static void record_event(struct netlink *netlink, const struct netlink_qdisc_event *event)
{
	(void)netlink;
	received = *event;
}

enum send_outcome {
	SEND_SUCCEEDS,
	SEND_FAILS,
};

static void test_request(const char *request, enum send_outcome outcome)
{
	bool fail_send = outcome == SEND_FAILS;

	struct netlink netlink = { .socket = nl_socket_alloc() };
	struct response_context context = { .request = request };
	struct nl_msg *message = nlmsg_alloc();
	char error[128] = "";

	assert(netlink.socket != NULL);
	assert(message != NULL);
	now_us = SECOND;
	polls = 0U;
	interrupt_wait = false;
	acknowledge = true;
	response = &context;
	send_result = fail_send ? -NLE_FAILURE : 1;
	assert(send_request(&netlink, message, &context, error, sizeof(error)) ==
	       (fail_send ? -1 : 0));
	assert(polls == (fail_send ? 0U : 1U));
	if (fail_send)
		assert(strstr(error, request) != NULL);
	netlink_close(&netlink);
}

static void test_qdisc_events(void)
{
	struct netlink netlink = { .netlink_qdisc_event = record_event };
	struct tcmsg tc = { .tcm_ifindex = 7, .tcm_handle = 0x10000, .tcm_parent = TC_H_ROOT };
	struct nl_msg *message = nlmsg_alloc_simple(RTM_NEWQDISC, 0);

	assert(message != NULL);
	/* Reject truncated kernel payloads before invoking the event handler. */
	assert(handle_event(message, &netlink) == NL_OK);
	assert(netlink.event_parse_failed);
	assert(received.qdisc.interface_index == 0U);
	netlink.event_parse_failed = false;

	assert(nlmsg_append(message, &tc, sizeof(tc), NLMSG_ALIGNTO) == 0);
	assert(handle_event(message, &netlink) == NL_OK);
	assert(!netlink.event_parse_failed);
	assert(received.type == NETLINK_QDISC_EVENT_CREATED);
	assert(received.qdisc.interface_index == 7U);
	assert(received.qdisc.handle == tc.tcm_handle);
	assert(received.qdisc.parent == TC_H_ROOT);

	nlmsg_hdr(message)->nlmsg_type = RTM_DELQDISC;
	assert(handle_event(message, &netlink) == NL_OK);
	assert(received.type == NETLINK_QDISC_EVENT_REMOVED);

	nlmsg_hdr(message)->nlmsg_type = RTM_NEWLINK;
	received.qdisc.interface_index = 0U;
	assert(handle_event(message, &netlink) == NL_OK);
	assert(received.qdisc.interface_index == 0U);
	assert(!netlink.event_parse_failed);
	nlmsg_free(message);
}

static char link_name[IF_NAMESIZE];
static struct netlink_link_event link_received;

static void record_link(struct netlink *netlink, const struct netlink_link_event *event)
{
	(void)netlink;
	link_received = *event;
	(void)snprintf(link_name, sizeof(link_name), "%s", event->name);
}

/* RTM_NEWLINK reaches the link handler with the name, index and IFF_UP. */
static void test_link_events(void)
{
	struct netlink netlink = { .netlink_qdisc_event = record_event,
				   .netlink_link_event = record_link };
	struct ifinfomsg link = { .ifi_index = 9, .ifi_flags = IFF_UP };
	struct nl_msg *message = nlmsg_alloc_simple(RTM_NEWLINK, 0);

	assert(message != NULL);
	assert(nlmsg_append(message, &link, sizeof(link), NLMSG_ALIGNTO) == 0);
	/* No name: the event cannot be matched, so it counts as unparsable. */
	assert(handle_event(message, &netlink) == NL_OK);
	assert(netlink.event_parse_failed);
	netlink.event_parse_failed = false;
	assert(nla_put_string(message, IFLA_IFNAME, "pppoe-wan") == 0);
	assert(handle_event(message, &netlink) == NL_OK);
	assert(!netlink.event_parse_failed);
	assert(link_received.interface_index == 9U && link_received.up);
	assert(strcmp(link_name, "pppoe-wan") == 0);
	nlmsg_free(message);

	link.ifi_flags = 0U;
	message = nlmsg_alloc_simple(RTM_NEWLINK, 0);
	assert(message != NULL);
	assert(nlmsg_append(message, &link, sizeof(link), NLMSG_ALIGNTO) == 0);
	assert(nla_put_string(message, IFLA_IFNAME, "pppoe-wan") == 0);
	assert(handle_event(message, &netlink) == NL_OK);
	assert(!link_received.up);
	nlmsg_free(message);
}

int main(void)
{
	test_response(REPLY_NONE);
	test_response(REPLY_NONE_INTERRUPTED);
	test_response(REPLY_ACKNOWLEDGED);
	test_qdisc_events();
	test_link_events();
	test_request(NETLINK_REQUEST_QDISC_DUMP, SEND_SUCCEEDS);
	test_request(NETLINK_REQUEST_QDISC_DUMP, SEND_FAILS);
	test_request(NETLINK_REQUEST_QDISC_CHANGE, SEND_SUCCEEDS);
	test_request(NETLINK_REQUEST_QDISC_CHANGE, SEND_FAILS);
	puts("netlink request, deadline and event tests passed");
	return 0;
}
