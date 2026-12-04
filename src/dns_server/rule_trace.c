/*************************************************************************
 *
 * Copyright (C) 2018-2025 Ruilin Peng (Nick) <pymumu@gmail.com>.
 *
 * smartdns is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * smartdns is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "rule_trace.h"
#include "dns_server.h"
#include "smartdns/util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static atomic_t _rule_trace_next_id = ATOMIC_INIT(0);

/* Short names for enum domain_rule types (actions), in enum order. Used by the match
 * summary event so a trace shows which rule types a domain carries. */
static const char *_rule_trace_action_names[DOMAIN_RULE_MAX] = {
	[DOMAIN_RULE_FLAGS] = "flags",
	[DOMAIN_RULE_ADDRESS_IPV4] = "address-ipv4",
	[DOMAIN_RULE_ADDRESS_IPV6] = "address-ipv6",
	[DOMAIN_RULE_NAMESERVER] = "nameserver",
	[DOMAIN_RULE_CHECKSPEED] = "speed-check",
	[DOMAIN_RULE_IPSET] = "ipset",
	[DOMAIN_RULE_NFTSET_IP] = "nftset-ip",
	[DOMAIN_RULE_IPSET_IPV4] = "ipset-ipv4",
	[DOMAIN_RULE_GROUP] = "group",
	[DOMAIN_RULE_NFTSET_IP6] = "nftset-ip6",
	[DOMAIN_RULE_IPSET_IPV6] = "ipset-ipv6",
	[DOMAIN_RULE_HTTPS] = "https",
	[DOMAIN_RULE_SRV] = "srv",
	[DOMAIN_RULE_RESPONSE_MODE] = "response-mode",
	[DOMAIN_RULE_CNAME] = "cname",
	[DOMAIN_RULE_TTL] = "ttl",
	[DOMAIN_RULE_NAME] = "name",
	[DOMAIN_RULE_TXT] = "txt",
};

struct rule_trace *rule_trace_new(void)
{
	struct rule_trace *trace = calloc(1, sizeof(*trace));
	if (trace == NULL) {
		return NULL;
	}

	atomic_set(&trace->refcnt, 1);
	trace->id = (unsigned int)atomic_inc_return(&_rule_trace_next_id);
	pthread_mutex_init(&trace->lock, NULL);
	return trace;
}

struct rule_trace *rule_trace_get(struct rule_trace *trace)
{
	if (trace == NULL) {
		return NULL;
	}

	atomic_add(1, &trace->refcnt);
	return trace;
}

void rule_trace_put(struct rule_trace *trace)
{
	if (trace == NULL) {
		return;
	}

	if (atomic_dec_return(&trace->refcnt) != 0) {
		return;
	}

	pthread_mutex_destroy(&trace->lock);
	free(trace);
}

void rule_trace_add_event(struct rule_trace *trace, const char *stage, const char *action, const char *rule_name,
						  const char *matched, int terminate, const char *fmt, ...)
{
	struct rule_trace_event_info *event = NULL;
	char detail[sizeof(event->detail)];
	va_list ap;
	int i = 0;

	if (trace == NULL) {
		return;
	}

	va_start(ap, fmt);
	vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);

	pthread_mutex_lock(&trace->lock);
	/* Record identical events only once: some instrumented helpers run per
	 * record or per callback and would otherwise flood the trace. */
	for (i = 0; i < trace->event_count; i++) {
		event = &trace->events[i];
		if (strcmp(event->stage, stage) == 0 && strcmp(event->action, action) == 0 &&
			strcmp(event->detail, detail) == 0) {
			pthread_mutex_unlock(&trace->lock);
			return;
		}
	}

	if (trace->event_count >= RULE_TRACE_MAX_EVENTS) {
		pthread_mutex_unlock(&trace->lock);
		return;
	}

	event = &trace->events[trace->event_count++];
	safe_strncpy(event->stage, stage, sizeof(event->stage));
	safe_strncpy(event->action, action, sizeof(event->action));
	if (rule_name != NULL) {
		safe_strncpy(event->rule_name, rule_name, sizeof(event->rule_name));
	}
	if (matched != NULL) {
		safe_strncpy(event->matched, matched, sizeof(event->matched));
	}
	safe_strncpy(event->detail, detail, sizeof(event->detail));
	event->terminate = terminate;
	pthread_mutex_unlock(&trace->lock);
}

static const char *_rule_trace_request_rule_name(struct dns_request *request)
{
	struct dns_name_rule *name_rule = NULL;

	if (request == NULL || request->domain_rule.rules[DOMAIN_RULE_NAME] == NULL) {
		return "";
	}

	name_rule = (struct dns_name_rule *)request->domain_rule.rules[DOMAIN_RULE_NAME];
	return name_rule->name != NULL ? name_rule->name : "";
}

void rule_trace_add(struct dns_request *request, const char *stage, const char *action, int terminate,
					const char *fmt, ...)
{
	struct rule_trace_event_info tmp_event;
	char detail[sizeof(tmp_event.detail)];
	va_list ap;

	if (request == NULL || request->trace == NULL) {
		return;
	}

	va_start(ap, fmt);
	vsnprintf(detail, sizeof(detail), fmt, ap);
	va_end(ap);

	rule_trace_add_event(request->trace, stage, action, _rule_trace_request_rule_name(request), request->domain,
						 terminate, "%s", detail);
}

void rule_trace_match_summary(struct dns_request *request)
{
	char detail[256];
	int pos = 0;
	int found = 0;
	int i = 0;

	if (request == NULL || request->trace == NULL) {
		return;
	}

	pos = snprintf(detail, sizeof(detail), "actions:");
	for (i = 0; i < DOMAIN_RULE_MAX; i++) {
		const char *name = NULL;

		if (request->domain_rule.rules[i] == NULL) {
			continue;
		}

		if (i == DOMAIN_RULE_NAME) {
			/* The rule name is attribution metadata, not an action: it
			 * produces no behaviour and is already carried by the rule=
			 * field of every event. */
			continue;
		}

		name = _rule_trace_action_names[i];
		if (name == NULL) {
			continue;
		}

		pos += snprintf(detail + pos, sizeof(detail) - (size_t)pos, "%s%s", found ? "," : " ", name);
		found++;
		if (pos >= (int)sizeof(detail) - 1) {
			break;
		}
	}

	if (found == 0) {
		rule_trace_add(request, "match", "match", 0, "no rule matched");
		return;
	}

	rule_trace_add(request, "match", "match", 0, "%s", detail);
}
