#define _GNU_SOURCE

#include "daemon/state.h"
#include "logging/log.h"

#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../src/daemon/pingers.c"
#include "../../src/daemon/native_pinger.c"
#include "../../src/daemon/child_pingers.c"
#include "constants/latency.h"
#include "constants/units.h"

static int timer_delay;
static int add_result;
static enum icmp_receive_result receive_result;
static unsigned int discards;
static unsigned int receives;
static unsigned int records;
static unsigned int updates;
static unsigned int warnings;
static uint64_t fake_monotonic_us = 10U * SECOND;
static uint64_t fake_realtime_us = 100U * SECOND;
static int64_t clock_step_us;
static uint64_t last_recorded_us;
static uint64_t accepted_age_us;

int __wrap_native_tick(
	struct native_session *session,
	uint64_t now_us,
	uint64_t realtime_us,
	char *error,
	size_t error_size
);

int __wrap_native_tick(
	struct native_session *session,
	uint64_t now_us,
	uint64_t realtime_us,
	char *error,
	size_t error_size
)
{
	(void)realtime_us;
	(void)error;
	(void)error_size;
	fake_monotonic_us = now_us + 2U * MILLISECOND;
	session->next_send_us = fake_monotonic_us + 50U * MILLISECOND;
	return 0;
}

bool __wrap_read_clock_us(clockid_t identifier, uint64_t *timestamp_us);

bool __wrap_read_clock_us(clockid_t identifier, uint64_t *timestamp_us)
{
	*timestamp_us = identifier == CLOCK_MONOTONIC ? fake_monotonic_us : fake_realtime_us;
	return true;
}

int uloop_fd_add(struct uloop_fd *descriptor, unsigned int flags)
{
	assert(flags == (ULOOP_READ | ULOOP_ERROR_CB));
	if (add_result != 0)
		return add_result;
	descriptor->registered = true;
	return 0;
}

int uloop_fd_delete(struct uloop_fd *descriptor)
{
	descriptor->registered = false;
	return 0;
}

int uloop_timeout_set(struct uloop_timeout *timer, int milliseconds)
{
	timer_delay = milliseconds;
	timer->pending = true;
	return 0;
}

int uloop_timeout_cancel(struct uloop_timeout *timer)
{
	timer->pending = false;
	return 0;
}

int uloop_process_add(struct uloop_process *process)
{
	(void)process;
	assert(0 && "the native pinger must never register a child");
	return -1;
}

void ustream_free(struct ustream *stream)
{
	(void)stream;
	assert(0 && "the native pinger must never register a stream");
}

static unsigned int notices;

void log_message(enum log_level level, const char *format, ...)
{
	(void)format;
	if (level == LOG_LEVEL_WARNING)
		warnings++;
	if (level == LOG_LEVEL_NOTICE)
		notices++;
}

/* pingers_reopen() reaches the session opening; links not ready keeps it closed. */
bool links_ready(const struct daemon *daemon)
{
	(void)daemon;
	return false;
}

/* Every active slot polls the same address here. */
void reflectors_active(const struct daemon *daemon, const char *targets[])
{
	(void)daemon;
	for (size_t index = 0U; index < CONFIG_MAX_REFLECTORS; index++)
		targets[index] = "198.51.100.9";
}

static uint64_t health_reset_us;

void reflectors_reset_health(struct daemon *daemon, uint64_t timestamp_us)
{
	(void)daemon;
	health_reset_us = timestamp_us;
}

void ustream_consume(struct ustream *stream, int length)
{
	(void)stream;
	(void)length;
	assert(0 && "no child pinger runs here");
}

char *ustream_get_read_buf(struct ustream *stream, int *length)
{
	(void)stream;
	(void)length;
	assert(0 && "no child pinger runs here");
	return NULL;
}

void ustream_set_read_blocked(struct ustream *stream, bool blocked)
{
	(void)stream;
	(void)blocked;
	assert(0 && "no child pinger runs here");
}

void ustream_fd_init(struct ustream_fd *stream, int descriptor)
{
	(void)stream;
	(void)descriptor;
	assert(0 && "no child pinger runs here");
}

size_t reflectors_find(const struct daemon *daemon, const char *target)
{
	(void)daemon;
	assert(strcmp(target, "192.0.2.1") == 0);
	return 0U;
}

void reflectors_record(
	struct daemon *daemon,
	size_t slot,
	const struct latency_sample *sample,
	uint64_t response_us,
	struct latency_observation *observation
)
{
	(void)daemon;
	(void)sample;
	last_recorded_us = response_us;
	assert(slot == 0U);
	*observation = (struct latency_observation){ 0 };
	records++;
}

void shaper_update(
	struct daemon *daemon,
	const struct latency_observation *observation,
	const struct latency_sample *sample
)
{
	(void)daemon;
	(void)observation;
	(void)sample;
	updates++;
}

enum icmp_receive_result __wrap_icmp_receive(
	const struct icmp_socket *channel,
	enum icmp_mode mode,
	struct icmp_reply *reply,
	char *error,
	size_t error_size
);
void __wrap_icmp_close(struct icmp_socket *channel);
void __wrap_icmp_discard_errors(const struct icmp_socket *channel);
bool __wrap_native_accept(
	struct native_session *session,
	const struct icmp_reply *reply,
	uint64_t now_us,
	uint64_t realtime_us,
	struct latency_sample *sample,
	uint64_t *response_us
);

enum icmp_receive_result __wrap_icmp_receive(
	const struct icmp_socket *channel,
	enum icmp_mode mode,
	struct icmp_reply *reply,
	char *error,
	size_t error_size
)
{
	(void)mode;
	assert(channel->fd == 91);
	receives++;
	*reply = (struct icmp_reply){ 0 };
	if (receive_result == ICMP_RECEIVE_ERROR)
		(void)snprintf(error, error_size, "injected receive failure");
	return receive_result;
}

void __wrap_icmp_discard_errors(const struct icmp_socket *channel)
{
	assert(channel->fd == 91);
	discards++;
}

void __wrap_icmp_close(struct icmp_socket *channel)
{
	assert(!channel->fd || channel->fd == 91 || channel->fd == -1);
	channel->fd = -1;
}

bool __wrap_native_accept(
	struct native_session *session,
	const struct icmp_reply *reply,
	uint64_t now_us,
	uint64_t realtime_us,
	struct latency_sample *sample,
	uint64_t *response_us
)
{
	(void)session;
	(void)reply;
	*sample = (struct latency_sample){ .timestamp_us = realtime_us };
	(void)strcpy(sample->target, "192.0.2.1");
	*response_us = now_us - accepted_age_us;
	/* Inject a wall-clock step after native acceptance but before daemon recording. */
	if (clock_step_us != 0) {
		fake_realtime_us = (uint64_t)((int64_t)fake_realtime_us + clock_step_us);
		clock_step_us = 0;
	}
	return true;
}

static void initialize(struct daemon *daemon, const struct config *config)
{
	const struct latency_settings settings = { .method = PINGER_METHOD_NATIVE };

	struct daemon_pingers *pingers = &daemon->pingers;
	struct latency *latency = &pingers->latency;
	struct native_session *session = &latency->native;
	struct icmp_socket *channel_socket = &session->channels[NATIVE_CHANNEL_IPV4];
	struct pinger_socket_watch *watch = &pingers->native_watches[NATIVE_CHANNEL_IPV4];

	memset(daemon, 0, sizeof(*daemon));
	daemon->config = config;
	latency_init(latency, &settings);
	latency->active = true;
	channel_socket->fd = 91;
	watch->daemon = daemon;
	watch->channel = 0U;
}

/* The ping interface coming up retries a failed session at once and reopens one bound to an old index. */
static void test_ping_interface_link_events(void)
{
	static struct daemon daemon;
	const struct config config = { .ping_interface = "pppoe-wan",
				       .interface_up_check_interval_us = 10U * SECOND };
	struct daemon_pingers *pingers = &daemon.pingers;
	struct latency *latency = &pingers->latency;
	struct netlink_link_event event = { .interface_index = 6U,
					    .name = "pppoe-wan",
					    .up = true };
	unsigned int before = notices;

	initialize(&daemon, &config);
	(void)strcpy(latency->interface, "pppoe-wan");
	latency->active = false;
	pingers->observation_failed = true;
	pingers->next_attempt_us = 20U * SECOND;
	event.up = false;
	pingers_link_event(&daemon, &event);
	assert(pingers->next_attempt_us == 20U * SECOND);
	event.up = true;
	event.name = "eth9";
	pingers_link_event(&daemon, &event);
	assert(pingers->next_attempt_us == 20U * SECOND);
	event.name = "pppoe-wan";
	pingers_link_event(&daemon, &event);
	assert(pingers->next_attempt_us == 0U && notices == before + 1U);

	/* An open session bound to index 5 sees the interface return as 6: reopen. */
	initialize(&daemon, &config);
	(void)strcpy(latency->interface, "pppoe-wan");
	pingers->interface_index = 5U;
	pingers_link_event(&daemon, &event);
	assert(!latency->active && notices == before + 2U);
	initialize(&daemon, &config);
	(void)strcpy(latency->interface, "pppoe-wan");
	pingers->interface_index = 6U;
	pingers_link_event(&daemon, &event);
	assert(latency->active && notices == before + 2U);
	pingers_close(&daemon);

	/* irtt binds to no interface. */
	initialize(&daemon, &config);
	daemon.pinger_method = PINGER_METHOD_IRTT;
	pingers->observation_failed = true;
	pingers->next_attempt_us = 20U * SECOND;
	pingers_link_event(&daemon, &event);
	assert(pingers->next_attempt_us == 20U * SECOND);
	pingers->observation_failed = false;
	latency->active = false;
}

/* Waking pingers wait two ping intervals for replies; IRTT also its handshake. */
static void test_setup_grace(void)
{
	static struct daemon daemon;
	const struct config config = { .reflector_ping_interval_us = 300U * MILLISECOND };
	struct daemon_pingers *pingers = &daemon.pingers;
	struct latency *latency = &pingers->latency;

	initialize(&daemon, &config);
	latency->active = false;
	pingers_resume(&daemon, 50U * SECOND);
	assert(pingers->grace_until_us == 50U * SECOND + 600U * MILLISECOND);
	assert(health_reset_us == pingers->grace_until_us);
	initialize(&daemon, &config);
	daemon.pinger_method = PINGER_METHOD_IRTT;
	latency->active = false;
	pingers_resume(&daemon, 50U * SECOND);
	assert(pingers->grace_until_us == 50U * SECOND + IRTT_START_GRACE_US);
	assert(health_reset_us == pingers->grace_until_us);
}

/*
 * A rotated slot: native probes reopen every target at once and ask no extra
 * grace; IRTT moves the slot's session alone and asks for its handshake.
 */
static void test_replace_slot(void)
{
	static struct daemon daemon;
	const struct config config = { .reflector_ping_interval_us = 300U * MILLISECOND };
	const struct latency_settings irtt = { .method = PINGER_METHOD_IRTT,
					       .reflector_ping_interval_us = 300U * MILLISECOND };
	struct daemon_pingers *pingers = &daemon.pingers;
	struct latency *latency = &pingers->latency;
	struct latency_child *first = &latency->children[0];
	struct latency_child *second = &latency->children[1];
	const struct uloop_timeout *start_timer = &pingers->start_timer;

	initialize(&daemon, &config);
	assert(pingers_replace_slot(&daemon, 1U, 10U * SECOND) == 0U);
	/* Reopened; links are not ready here, so the session stays closed. */
	assert(!latency->active);

	initialize(&daemon, &config);
	daemon.pinger_method = PINGER_METHOD_IRTT;
	latency_init(latency, &irtt);
	latency->active = true;
	latency->child_count = 2U;
	first->target = "192.0.2.1";
	second->target = "192.0.2.2";
	first->next_start_us = 99U * SECOND;
	second->next_start_us = 99U * SECOND;
	fake_monotonic_us = 10U * SECOND;
	assert(pingers_replace_slot(&daemon, 1U, 10U * SECOND) == IRTT_START_GRACE_US);
	assert(latency->active && strcmp(first->target, "192.0.2.1") == 0);
	assert(strcmp(second->target, "198.51.100.9") == 0);
	/* The next ping slot begins at 10.2 s; the second of two sessions starts halfway. */
	assert(second->next_start_us == 10U * SECOND + 350U * MILLISECOND);
	assert(start_timer->pending && timer_delay == 350);
	pingers_close(&daemon);
	assert(!start_timer->pending);
}

int main(void)
{
	static struct daemon daemon;
	const struct config config = { .interface_up_check_interval_us = 10U * SECOND };

	test_ping_interface_link_events();
	test_setup_grace();
	test_replace_slot();
	initialize(&daemon, &config);
	handle_native_tick(&daemon.pingers.native_timer);
	assert(timer_delay == 50);
	daemon.pingers.latency.native.next_send_us = SECOND + 1U;
	assert(schedule_native_tick(&daemon, SECOND) == 0 && timer_delay == 1);
	assert(native_pinger_watch(&daemon));
	assert(daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket.registered);
	assert(!daemon.pingers.native_watches[NATIVE_CHANNEL_IPV6].socket.registered);
	assert(daemon.pingers.native_timer.pending);
	pingers_close(&daemon);
	assert(!daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket.registered);
	assert(!daemon.pingers.native_timer.pending);
	assert(!daemon.pingers.latency.active);
	assert(daemon.pingers.latency.native.channels[NATIVE_CHANNEL_IPV4].fd == -1);
	initialize(&daemon, &config);
	add_result = -1;
	assert(!native_pinger_watch(&daemon));
	assert(!daemon.pingers.latency.active && daemon.pingers.next_attempt_us > 0U);
	add_result = 0;
	initialize(&daemon, &config);
	receive_result = ICMP_RECEIVE_IGNORED;
	receives = 0U;
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(receives == 64U && records == 0U && updates == 0U);
	receive_result = ICMP_RECEIVE_REPLY;
	unsigned int before = warnings;
	assert(!daemon.pingers.replied);
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(records == 64U && updates == 64U && warnings == before + 1U);
	assert(daemon.pingers.replied);
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(records == 128U && warnings == before + 1U);
	clock_step_us = (int64_t)SECOND;
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(records == 192U && updates == 192U && last_recorded_us == fake_monotonic_us);
	clock_step_us = -(int64_t)SECOND;
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(records == 256U && updates == 256U && last_recorded_us == fake_monotonic_us);
	accepted_age_us = LATENCY_STALE_RESPONSE_US + 1U;
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(records == 320U && updates == 256U);
	assert(last_recorded_us == fake_monotonic_us - accepted_age_us);
	/* An error event empties the error queue once, then reads replies as usual. */
	daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket.error = true;
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(discards == 1U && records == 384U);
	assert(!daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket.error);
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(discards == 1U && records == 448U);
	receive_result = ICMP_RECEIVE_ERROR;
	handle_native_reply(&daemon.pingers.native_watches[NATIVE_CHANNEL_IPV4].socket, ULOOP_READ);
	assert(!daemon.pingers.latency.active && daemon.pingers.next_attempt_us > 0U);
	puts("native pinger daemon tests passed");
	return 0;
}
