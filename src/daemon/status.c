#define _GNU_SOURCE

#include "daemon/state.h"

#include "common/rate.h"

/* A direction with no CAKE reports only its interface. */
static void status_direction(
	const struct links_direction *link,
	const struct controller_direction *control,
	struct status_direction *status
)
{
	const struct cake_observation *cake = &link->cake;

	*status = (struct status_direction){ .interface = link->interface };
	if (link->cake_state != LINKS_CAKE_AVAILABLE || !cake->has_bandwidth)
		return;
	status->available = true;
	status->shaper_bps = cake->bandwidth_bps;
	if (link->traffic_valid) {
		status->achieved_bps = link->traffic_rate_bps;
		status->load_e6 = load_ratio_e6(link->traffic_rate_bps, cake->bandwidth_bps);
	}
	status->delay_us = control->average_delay_us;
	status->bufferbloat = control->congestion == CONTROLLER_CONGESTION_DETECTED;
}

static void status_reflectors(
	const struct daemon *daemon,
	uint64_t timestamp_us,
	struct status_snapshot *snapshot
)
{
	const struct daemon_reflectors *reflectors = &daemon->reflectors;
	const struct reflector_health_config *health_config = &reflectors->health_config;
	const struct config *config = daemon->config;
	size_t position;

	snapshot->health_window = health_config->detection_window;
	snapshot->reflector_count = (size_t)config->reflector_count;
	for (position = 0U; position < snapshot->reflector_count; position++) {
		size_t index = reflectors->order[position];
		const struct reflector_last_reply *last = &reflectors->last[index];
		const struct latency_tracker *tracker = &reflectors->trackers[index];
		const struct latency_direction_tracker *download =
			&tracker->directions[DIRECTION_DOWNLOAD];
		const struct latency_direction_tracker *upload =
			&tracker->directions[DIRECTION_UPLOAD];
		const struct reflector_health *health = &reflectors->health[position];
		struct status_reflector *status = &snapshot->reflectors[position];

		*status = (struct status_reflector){
			.index = index,
			.active = position < (size_t)config->no_pingers,
		};
		if (status->active)
			status->missed = health->offence_count;
		if (!last->valid)
			continue;
		status->replied = true;
		status->rtt_us = last->rtt_us;
		status->baseline_rtt_us = download->baseline_us + upload->baseline_us;
		status->delay_us[DIRECTION_DOWNLOAD] = last->delay_us[DIRECTION_DOWNLOAD];
		status->delay_us[DIRECTION_UPLOAD] = last->delay_us[DIRECTION_UPLOAD];
		status->reply_age_us =
			timestamp_us > last->response_us ? timestamp_us - last->response_us : 0U;
	}
}

void status_snapshot(struct daemon *daemon, uint64_t timestamp_us, struct status_snapshot *snapshot)
{
	const struct daemon_links *links = &daemon->links;
	const struct daemon_shaper *shaper = &daemon->shaper;
	const struct controller *controller = &shaper->controller;
	const struct controller_activity *activity = &daemon->activity;
	struct tcpdelay_estimate estimate;
	bool estimated;
	size_t index;

	for (index = 0U; index < DIRECTION_COUNT; index++)
		status_direction(
			&links->directions[index],
			&controller->directions[index],
			&snapshot->directions[index]
		);
	snapshot->state = activity->state;
	status_reflectors(daemon, timestamp_us, snapshot);
	estimated = tcp_estimate(daemon, timestamp_us, &estimate);
	for (index = 0U; estimated && index < DIRECTION_COUNT; index++) {
		struct status_direction *direction = &snapshot->directions[index];

		direction->tcp_queue_valid = direction->available && estimate.valid[index];
		direction->tcp_queue_us = estimate.queue_us[index];
	}
}
