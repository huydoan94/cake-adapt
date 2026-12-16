/* The reflectors part's recent added delay, used as the TCP queue bound. */
#include "daemon/reflectors.c"
#include "constants/units.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct config config = { .no_pingers = 6U };
static struct daemon test_daemon = { .config = &config };

/* The collaborators of a replacement, recorded. */
static unsigned int warnings;
static unsigned int replaced_slots;
static size_t replaced_slot;
static uint64_t slot_grace_us;

void log_message(enum log_level level, const char *format, ...)
{
	(void)format;
	if (level == LOG_LEVEL_WARNING)
		warnings++;
}

uint64_t pingers_replace_slot(struct daemon *daemon, size_t slot, uint64_t timestamp_us)
{
	(void)daemon;
	(void)timestamp_us;
	replaced_slot = slot;
	replaced_slots++;
	return slot_grace_us;
}

void reflector_rotate(size_t *order, size_t reflector_count, size_t active_count, size_t pinger)
{
	size_t swapped = order[pinger];

	(void)reflector_count;
	order[pinger] = order[active_count];
	order[active_count] = swapped;
}

void reflector_health_reset(struct reflector_health *health, uint64_t start_us)
{
	health->last_response_us = start_us;
	health->offence_count = 0U;
}

void tracker_reset(struct latency_tracker *tracker)
{
	(void)tracker;
}

/* Every slot replies once at time, with the given added round-trip delays (ms). */
static int64_t replies(const int64_t delays_ms[6], uint64_t time)
{
	struct daemon_reflectors *reflectors = &test_daemon.reflectors;

	for (size_t slot = 0U; slot < 6U; slot++)
		recent_delay_add(
			&reflectors->recent[slot],
			delays_ms[slot] * (int64_t)MILLISECOND,
			time + slot * 50U * MILLISECOND
		);
	return reflectors_recent_delay_us(&test_daemon, time + SECOND / 2U);
}

/* One slot keeps its largest delay over the current and previous second. */
static void one_slot_window(void)
{
	struct reflector_recent_delay recent = { 0 };
	int64_t value;

	recent_delay_add(&recent, 30 * (int64_t)MILLISECOND, 10U * SECOND);
	/* A low reply in the same second leaves it. */
	recent_delay_add(&recent, 5 * (int64_t)MILLISECOND, 10U * SECOND + 500U * MILLISECOND);
	assert(recent_delay_value(&recent, 10U, &value) && value == 30 * (int64_t)MILLISECOND);
	/* The previous second still counts. */
	recent_delay_add(&recent, 4 * (int64_t)MILLISECOND, 11U * SECOND);
	assert(recent_delay_value(&recent, 11U, &value) && value == 30 * (int64_t)MILLISECOND);
	/* Once the high second is two seconds old, it falls. */
	recent_delay_add(&recent, 3 * (int64_t)MILLISECOND, 12U * SECOND);
	assert(recent_delay_value(&recent, 12U, &value) && value == 4 * (int64_t)MILLISECOND);
	/* A slot that did not reply in the current or previous second does not count. */
	assert(!recent_delay_value(&recent, 14U, &value));
	/* After a gap without replies, only the new second counts. */
	recent_delay_add(&recent, 7 * (int64_t)MILLISECOND, 20U * SECOND);
	assert(recent_delay_value(&recent, 20U, &value) && value == 7 * (int64_t)MILLISECOND);
}

/*
 * The router pattern of 2026-10-06: one reflector answering 50 ms late among
 * prompt ones opened the bound, and the TCP upload estimate filled it.
 */
static void median_across_slots(void)
{
	const int64_t prompt[6] = { 3, 2, 4, 3, 2, 3 };
	const int64_t one_slow[6] = { 3, 2, 50, 3, 2, 3 };
	const int64_t queue[6] = { 31, 30, 33, 30, 32, 30 };
	const int64_t high_baseline[6] = { 0, 30, 31, 30, 32, 30 };

	assert(reflectors_recent_delay_us(&test_daemon, 5U * SECOND) == -1);
	assert(replies(prompt, 10U * SECOND) == 3 * (int64_t)MILLISECOND);
	assert(replies(one_slow, 11U * SECOND) == 3 * (int64_t)MILLISECOND);
	/* A queue on the access link delays every reflector, so the bound rises. */
	assert(replies(queue, 20U * SECOND) == 30 * (int64_t)MILLISECOND);
	/* One reflector whose baseline sits too high does not hold the bound down. */
	assert(replies(high_baseline, 30U * SECOND) == 30 * (int64_t)MILLISECOND);
	/* Two seconds after the last replies, no slot counts. */
	assert(reflectors_recent_delay_us(&test_daemon, 32U * SECOND) == -1);
}

/*
 * A replacement moves the slot to a standby reflector; the slot's health
 * checks wait for the grace the pinger part asks for (an IRTT handshake).
 */
static void replacement_waits_for_new_session(void)
{
	static struct config replacing = { .no_pingers = 2U,
					   .reflector_count = 3U,
					   .retain_reflector_stats = true };
	static struct daemon daemon = { .config = &replacing };
	struct daemon_reflectors *reflectors = &daemon.reflectors;
	struct reflector_health *health = &reflectors->health[1];
	const struct reflector_health *first = &reflectors->health[0];

	(void)strcpy(replacing.reflectors[0], "192.0.2.1");
	(void)strcpy(replacing.reflectors[1], "192.0.2.2");
	(void)strcpy(replacing.reflectors[2], "192.0.2.3");
	for (size_t index = 0U; index < 3U; index++)
		reflectors->order[index] = index;
	slot_grace_us = 3U * SECOND;
	replace_active_reflector(&daemon, 1U, 10U * SECOND);
	assert(replaced_slots == 1U && replaced_slot == 1U);
	assert(strcmp(reflector_name(&daemon, 1U), "192.0.2.3") == 0);
	assert(health->last_response_us == 13U * SECOND);
	/* Native probes and fping restart at once: no wait beyond the usual deadline. */
	slot_grace_us = 0U;
	replace_active_reflector(&daemon, 1U, 20U * SECOND);
	assert(replaced_slots == 2U && health->last_response_us == 20U * SECOND);
	/* Without a standby reflector the slot keeps its reflector and its session. */
	replacing.reflector_count = 2U;
	replace_active_reflector(&daemon, 0U, 30U * SECOND);
	assert(replaced_slots == 2U && first->last_response_us == 30U * SECOND);
}

/* More than five replacements within a minute are reported once, then counted afresh. */
static void replacement_burst_is_reported(void)
{
	static struct daemon daemon = { .config = &config };
	unsigned int before = warnings;

	for (unsigned int index = 0U; index < 5U; index++)
		count_replacement(&daemon, (10U + index) * SECOND);
	assert(warnings == before);
	count_replacement(&daemon, 20U * SECOND);
	assert(warnings == before + 1U);
	count_replacement(&daemon, 25U * SECOND);
	assert(warnings == before + 1U);
	/* A minute after the burst began, counting starts again. */
	count_replacement(&daemon, 71U * SECOND);
	assert(daemon.reflectors.burst_count == 1U && warnings == before + 1U);
	for (unsigned int index = 0U; index < 5U; index++)
		count_replacement(&daemon, (72U + index) * SECOND);
	assert(warnings == before + 2U);
}

int main(void)
{
	one_slot_window();
	median_across_slots();
	replacement_waits_for_new_session();
	replacement_burst_is_reported();
	puts("daemon reflector delay tests passed");
	return 0;
}
