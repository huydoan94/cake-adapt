#define _GNU_SOURCE

#include "latency/latency.h"
#include "latency/children.h"
#include "common/error.h"
#include "common/arith.h"
#include "config/defaults.h"
#include "constants/latency.h"
#include "constants/units.h"

#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wordexp.h>

static enum latency_probe_result
probe_result(enum latency_fping_line_result parsed, const char *line, char *error, size_t error_size)
{
	if (parsed == LATENCY_FPING_LINE_INVALID) {
		error_set(error, error_size, "unexpected fping output: %.160s", line);
		return LATENCY_PROBE_ERROR;
	}
	return parsed == LATENCY_FPING_LINE_SAMPLE ? LATENCY_PROBE_SUCCESS : LATENCY_PROBE_TIMEOUT;
}

static enum latency_probe_result fping_parse(
	const struct latency_child *child,
	const char *line,
	struct latency_sample *sample,
	char *error,
	size_t error_size
)
{
	(void)child;
	return probe_result(parse_fping_line(line, sample), line, error, error_size);
}

static enum latency_probe_result fping_ts_parse(
	const struct latency_child *child,
	const char *line,
	struct latency_sample *sample,
	char *error,
	size_t error_size
)
{
	(void)child;
	return probe_result(parse_fping_timestamp_line(line, sample), line, error, error_size);
}

/* fping runs until stopped, so any exit is a failure. */
static enum latency_probe_result
fping_exited(struct latency_child *child, char *error, size_t error_size)
{
	(void)child;
	(void)error;
	(void)error_size;
	return LATENCY_PROBE_ERROR;
}

/* -I, --iface or --iface=NAME: the user chose the interface. */
static bool selects_interface(const char *word)
{
	return strncmp(word, FPING_INTERFACE_SHORT, strlen(FPING_INTERFACE_SHORT)) == 0 ||
	       strcmp(word, FPING_INTERFACE_LONG) == 0 ||
	       strncmp(word, FPING_INTERFACE_LONG_PREFIX, strlen(FPING_INTERFACE_LONG_PREFIX)) == 0;
}

/* The name a selecting word gives: its suffix (-Ieth1, --iface=eth1) or the next word. */
static const char *selected_interface(char *const *words, size_t count, size_t index)
{
	const char *word = words[index];
	size_t short_length = strlen(FPING_INTERFACE_SHORT);
	size_t prefix_length = strlen(FPING_INTERFACE_LONG_PREFIX);

	if (strncmp(word, FPING_INTERFACE_LONG_PREFIX, prefix_length) == 0)
		return word + prefix_length;
	if (strncmp(word, FPING_INTERFACE_SHORT, short_length) == 0 && word[short_length] != '\0')
		return word + short_length;
	return index + 1U < count ? words[index + 1U] : "";
}

/* One fping for all targets; fping-ts adds ICMP timestamp requests (type 13). */
static int fping_open(
	struct latency *latency,
	const char *const *targets,
	size_t target_count,
	uint64_t timestamp_us,
	char *error,
	size_t error_size
)
{
	const struct latency_settings *settings = &latency->settings;
	uint64_t interval_us = settings->reflector_ping_interval_us;
	/* fping takes whole milliseconds, rounded to the nearest. */
	uint64_t period_ms = rounded_divide(interval_us, MICROSECONDS_PER_MILLISECOND);
	uint64_t response_interval_ms =
		rounded_divide(interval_us, target_count * MICROSECONDS_PER_MILLISECOND);
	uint64_t timeout_ms = rounded_divide(FPING_TIMEOUT_US, MICROSECONDS_PER_MILLISECOND);
	struct child_command command;
	char period[PINGER_ARGUMENT_SIZE];
	char interval[PINGER_ARGUMENT_SIZE];
	char timeout[PINGER_ARGUMENT_SIZE];
	bool interface_selected = false;
	size_t index;
	int ret;

	(void)timestamp_us;
	(void)snprintf(period, sizeof(period), "%" PRIu64, period_ms);
	(void)snprintf(interval, sizeof(interval), "%" PRIu64, response_interval_ms);
	(void)snprintf(timeout, sizeof(timeout), "%" PRIu64, timeout_ms);

	/* Up to 13 fixed arguments besides the targets. */
	if (child_command_init(&command, latency, 13U + target_count, error, error_size) != 0)
		return -1;
	child_command_add(&command, FPING_PATH);
	for (index = 0U; index < command.extra.we_wordc; index++) {
		child_command_add(&command, command.extra.we_wordv[index]);
		if (selects_interface(command.extra.we_wordv[index])) {
			interface_selected = true;
			(void)snprintf(
				latency->interface,
				sizeof(latency->interface),
				"%s",
				selected_interface(
					command.extra.we_wordv,
					command.extra.we_wordc,
					index
				)
			);
		}
	}
	/* Keep the SQM interface default, but honor an explicit routing override. */
	if (!interface_selected) {
		child_command_add(&command, FPING_INTERFACE_SHORT);
		child_command_add(&command, settings->interface);
	}
	child_command_add(&command, FPING_TIMESTAMP);
	child_command_add(&command, FPING_LOOP);
	child_command_add(&command, FPING_PERIOD);
	child_command_add(&command, period);
	child_command_add(&command, FPING_INTERVAL);
	child_command_add(&command, interval);
	child_command_add(&command, FPING_TIMEOUT);
	child_command_add(&command, timeout);
	if (pinger_uses_timestamps(settings->method))
		child_command_add(&command, FPING_ICMP_TIMESTAMP);
	for (index = 0U; index < target_count; index++)
		child_command_add(&command, targets[index]);

	ret = child_start(latency, 0U, command.argv, error, error_size);
	if (ret == 0) {
		latency->active = true;
		latency->child_count = 1U;
	}
	child_command_free(&command);
	return ret;
}

const struct child_ops fping_ops = {
	.name = PINGER_NAME_FPING,
	.open = fping_open,
	.parse = fping_parse,
	.exited = fping_exited,
};

const struct child_ops fping_ts_ops = {
	.name = PINGER_NAME_FPING,
	.open = fping_open,
	.parse = fping_ts_parse,
	.exited = fping_exited,
};
