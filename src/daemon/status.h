#ifndef DAEMON_STATUS_H_INCLUDED
#define DAEMON_STATUS_H_INCLUDED

/* status.c: the instance's status snapshot, from state the daemon already holds. */

#include "common/direction.h"
#include "controller/activity.h"
#include "controller/controller.h"
#include "constants/options.h"

#include <stdbool.h>
#include <stdint.h>

struct daemon;

struct status_direction {
	const char *interface;
	bool available;
	uint64_t shaper_bps;
	uint64_t achieved_bps;
	uint64_t load_e6;
	int64_t delay_us;
	bool bufferbloat;
	bool tcp_queue_valid;
	int64_t tcp_queue_us;
};

/*
 * A reflector, by its index in the configuration. The reply fields hold for
 * its latest reply, kept while it stands by; the missed health checks only
 * while it is active.
 */
struct status_reflector {
	size_t index;
	bool active;
	bool replied;
	int64_t rtt_us;
	int64_t baseline_rtt_us;
	int64_t delay_us[DIRECTION_COUNT];
	uint64_t reply_age_us;
	size_t missed;
};

struct status_snapshot {
	enum controller_activity_state state;
	struct status_direction directions[DIRECTION_COUNT];
	/* Health checks a reflector is judged over. */
	size_t health_window;
	/* The active reflectors in pinger slot order, then the standbys in turn. */
	size_t reflector_count;
	struct status_reflector reflectors[CONFIG_MAX_REFLECTORS];
};

/* One instance's current status, from state the daemon already holds. */
void status_snapshot(struct daemon *daemon, uint64_t timestamp_us, struct status_snapshot *snapshot);

#endif
