#define _GNU_SOURCE

#include "latency/latency.h"
#include "latency/children.h"
#include "latency/pinger.h"
#include "common/error.h"
#include "constants/latency.h"
#include "constants/options.h"
#include "constants/text.h"

#include <ctype.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void latency_init(struct latency *latency, const struct latency_settings *settings)
{
	size_t index;

	*latency = (struct latency){
		.ops = pinger_child_ops(settings->method),
		.settings = *settings,
	};
	native_init(&latency->native);
	for (index = 0U; index < CONFIG_MAX_REFLECTORS; index++) {
		struct latency_child *child = &latency->children[index];

		child->output_descriptor = -1;
		child->process_identifier = -1;
	}
}

/* ":port" to the end of the text: a colon, then digits only. */
static bool port_suffix(const char *colon)
{
	size_t digits = strspn(colon + 1, DECIMAL_DIGITS);

	return colon[0] == ':' && digits > 0U && colon[1U + digits] == '\0';
}

/* An IPv6 address with its port, "[2001:db8::1]:2112", as irtt reads it. */
static bool bracketed_port(const char *target)
{
	const char *close = target[0] == '[' ? strchr(target, ']') : NULL;
	size_t address_length = close != NULL ? (size_t)(close - target) - 1U : 0U;

	return address_length > 0U &&
	       strspn(target + 1, TARGET_IPV6_CHARACTERS) == address_length &&
	       port_suffix(close + 1);
}

bool latency_target_valid(const char *target)
{
	size_t length = strlen(target);

	/* An address or hostname; it never starts with '-', so fping cannot read it as an option. */
	return length > 0U && length < LATENCY_TARGET_SIZE &&
	       (bracketed_port(target) ||
		((target[0] == ':' || isalnum((unsigned char)target[0])) &&
		 strspn(target, TARGET_CHARACTERS) == length));
}

bool latency_target_has_port(const char *target)
{
	const char *colon = strchr(target, ':');

	return bracketed_port(target) || (colon != NULL && colon != target &&
					  strchr(colon + 1, ':') == NULL && port_suffix(colon));
}

bool latency_is_open(const struct latency *latency)
{
	return latency->active;
}

void latency_close(struct latency *latency)
{
	size_t index;

	native_close(&latency->native);
	for (index = 0U; index < CONFIG_MAX_REFLECTORS; index++) {
		struct latency_child *child = &latency->children[index];

		if (child->output_descriptor >= 0)
			(void)close(child->output_descriptor);
		child->output_descriptor = -1;
		child->target = NULL;
		/* A prefix may launch the pinger as a child; terminate the owned group too. */
		if (child->process_identifier > 0 && !child->stopping) {
			(void)kill(-child->process_identifier, SIGTERM);
			child->stopping = true;
		}
	}
	latency->active = false;
	latency->child_count = 0U;
}

int latency_open(
	struct latency *latency,
	const char *const *targets,
	size_t target_count,
	uint64_t timestamp_us,
	char *error,
	size_t error_size
)
{
	const struct latency_settings *settings = &latency->settings;

	/* fping_open() replaces it when ping_extra_args chooses fping's interface. */
	(void)snprintf(
		latency->interface,
		sizeof(latency->interface),
		"%s",
		settings->interface != NULL ? settings->interface : ""
	);
	if (pinger_is_native(settings->method)) {
		native_set_dscp(&latency->native, settings->dscp);
		if (native_open(
			    &latency->native,
			    pinger_icmp_mode(settings->method),
			    settings->interface,
			    targets,
			    target_count,
			    settings->reflector_ping_interval_us,
			    timestamp_us,
			    error,
			    error_size
		    ) != 0)
			return -1;
		latency->active = true;
		return 0;
	}
	return latency->ops->open(latency, targets, target_count, timestamp_us, error, error_size);
}

enum latency_line_result
latency_next_line(const char *data, size_t length, char line[LATENCY_OUTPUT_SIZE], size_t *consumed)
{
	const char *newline =
		memchr(data, '\n', length < LATENCY_OUTPUT_SIZE ? length : LATENCY_OUTPUT_SIZE);
	size_t line_length;

	if (newline == NULL) {
		return length < LATENCY_OUTPUT_SIZE ? LATENCY_LINE_INCOMPLETE :
						      LATENCY_LINE_TOO_LONG;
	}
	line_length = (size_t)(newline - data);
	*consumed = line_length + 1U;
	if (line_length > 0U && data[line_length - 1U] == '\r')
		line_length--;
	/* The newline occupies one of the LATENCY_OUTPUT_SIZE bytes, leaving room for NUL. */
	memcpy(line, data, line_length);
	line[line_length] = '\0';
	return LATENCY_LINE_READY;
}

enum latency_probe_result latency_handle_line(
	const struct latency *latency,
	size_t child_index,
	const char *line,
	struct latency_sample *sample,
	char *error,
	size_t error_size
)
{
	return latency->ops->parse(&latency->children[child_index], line, sample, error, error_size);
}
