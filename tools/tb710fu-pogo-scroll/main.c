/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* tb710fu-pogo-scroll: userland pixel-scroll daemon for the Pogo touchpad.
 *
 * The kernel exports raw two-finger centroid samples and a scroll-output
 * lease.  This daemon claims the lease, drives PogoScrollEngine, and maps its
 * abstract events to public CGEvent scroll/momentum phase fields.  Losing the
 * lease (crash, logout, sleep) makes the kernel restore its original HID
 * wheel path automatically.
 */
#include "PogoScrollEngine.h"
#include "PogoScrollCG.h"

#include <errno.h>
#include <math.h>
#include <mach/mach_time.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <time.h>
#include <unistd.h>

#define WIRE_SYSCTL "kern.tb710fu_pogo_scroll"
#define CLAIM_SYSCTL "kern.tb710fu_pogo_scroll_claim"
#define DEFAULT_CONFIG "/Library/Application Support/TB710FU/pogo-scroll.conf"
#define DEFAULT_CLAIM_RENEW_NS 250000000ull
#define LOOP_SLEEP_NS 4000000ull
#define STALL_NS 250000000ull
#define DIRECT_IDLE_CANCEL_NS 750000000ull

static volatile sig_atomic_t gStop;

static void on_signal(int sig)
{
    (void)sig;
    gStop = 1;
}

static void log_line(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    fputs("tb710fu-pogo-scroll: ", stderr);
    vfprintf(stderr, format, args);
    fputc('\n', stderr);
    fflush(stderr);
    va_end(args);
}

static uint64_t timebase_to_ns(uint64_t ticks)
{
    static mach_timebase_info_data_t timebase;
    if (timebase.denom == 0) {
        (void)mach_timebase_info(&timebase);
    }
    return (uint64_t)(((__uint128_t)ticks * timebase.numer) / timebase.denom);
}

/* Sample timestamps use mach_absolute_time (the kernel's clock).  Loop
 * scheduling uses the continuous clock, which keeps advancing while the
 * system sleeps, so a wake-up is detected as a long loop gap even when the
 * sample clock itself paused. */
static uint64_t monotonic_ns(void)
{
    return timebase_to_ns(mach_absolute_time());
}

static uint64_t continuous_ns(void)
{
    return timebase_to_ns(mach_continuous_time());
}

static void sleep_ns(uint64_t ns)
{
    struct timespec ts;
    ts.tv_sec = (time_t)(ns / 1000000000ull);
    ts.tv_nsec = (long)(ns % 1000000000ull);
    (void)nanosleep(&ts, NULL);
}

static char *trim(char *text)
{
    char *end;
    while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
    end = text + strlen(text);
    while (end > text &&
           (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) {
        *--end = '\0';
    }
    return text;
}

struct daemon_options {
    struct pogo_scroll_config scroll;
    int enabled;
    int invert_mode;        /* 0 = auto, 1 = yes, 2 = no */
    const char *config_path;
    int dry_run;
    int verbose;
    int request_access;
};

static void print_usage(const char *program)
{
    fprintf(stderr,
            "usage: %s [--config PATH] [--dry-run] [--verbose] [--request-access]\n",
            program);
}

static int parse_double_value(const char *text, double *out)
{
    char *end = NULL;
    double value;
    errno = 0;
    value = strtod(text, &end);
    if (end == text || errno != 0 || !isfinite(value)) return -1;
    while (*end == ' ' || *end == '\t') ++end;
    if (*end != '\0') return -1;
    *out = value;
    return 0;
}

static int parse_bool_value(const char *text, int *out)
{
    if (!strcasecmp(text, "1") || !strcasecmp(text, "true") ||
        !strcasecmp(text, "yes") || !strcasecmp(text, "on")) {
        *out = 1;
        return 0;
    }
    if (!strcasecmp(text, "0") || !strcasecmp(text, "false") ||
        !strcasecmp(text, "no") || !strcasecmp(text, "off")) {
        *out = 0;
        return 0;
    }
    return -1;
}

static void apply_config_value(struct daemon_options *options, const char *key,
                               const char *value)
{
    double number;
    int boolean;

    if (!strcmp(key, "base_gain")) {
        if (parse_double_value(value, &number) == 0) options->scroll.base_gain = number;
        else log_line("config: invalid base_gain=%s", value);
    } else if (!strcmp(key, "accel_gain")) {
        if (parse_double_value(value, &number) == 0) options->scroll.accel_gain = number;
        else log_line("config: invalid accel_gain=%s", value);
    } else if (!strcmp(key, "accel_reference")) {
        if (parse_double_value(value, &number) == 0) options->scroll.accel_reference = number;
        else log_line("config: invalid accel_reference=%s", value);
    } else if (!strcmp(key, "deadzone_raw")) {
        if (parse_double_value(value, &number) == 0) options->scroll.deadzone_raw = number;
        else log_line("config: invalid deadzone_raw=%s", value);
    } else if (!strcmp(key, "reanchor_raw")) {
        if (parse_double_value(value, &number) == 0) options->scroll.reanchor_raw = number;
        else log_line("config: invalid reanchor_raw=%s", value);
    } else if (!strcmp(key, "momentum_start")) {
        if (parse_double_value(value, &number) == 0) options->scroll.momentum_start = number;
        else log_line("config: invalid momentum_start=%s", value);
    } else if (!strcmp(key, "momentum_stop")) {
        if (parse_double_value(value, &number) == 0) options->scroll.momentum_stop = number;
        else log_line("config: invalid momentum_stop=%s", value);
    } else if (!strcmp(key, "momentum_decay")) {
        if (parse_double_value(value, &number) == 0) options->scroll.momentum_decay = number;
        else log_line("config: invalid momentum_decay=%s", value);
    } else if (!strcmp(key, "momentum_max")) {
        if (parse_double_value(value, &number) == 0) options->scroll.momentum_max = number;
        else log_line("config: invalid momentum_max=%s", value);
    } else if (!strcmp(key, "momentum_emit")) {
        if (parse_double_value(value, &number) == 0) options->scroll.momentum_emit = number;
        else log_line("config: invalid momentum_emit=%s", value);
    } else if (!strcmp(key, "lift_grace")) {
        if (parse_double_value(value, &number) == 0) options->scroll.lift_grace = number;
        else log_line("config: invalid lift_grace=%s", value);
    } else if (!strcmp(key, "gap_reset")) {
        if (parse_double_value(value, &number) == 0) options->scroll.gap_reset = number;
        else log_line("config: invalid gap_reset=%s", value);
    } else if (!strcmp(key, "max_step")) {
        if (parse_double_value(value, &number) == 0) options->scroll.max_step = number;
        else log_line("config: invalid max_step=%s", value);
    } else if (!strcmp(key, "invert")) {
        if (!strcasecmp(value, "auto")) options->invert_mode = 0;
        else if (!strcasecmp(value, "yes") || !strcasecmp(value, "1") ||
                 !strcasecmp(value, "true")) options->invert_mode = 1;
        else if (!strcasecmp(value, "no") || !strcasecmp(value, "0") ||
                 !strcasecmp(value, "false")) options->invert_mode = 2;
        else log_line("config: invalid invert=%s (auto/yes/no)", value);
    } else if (!strcmp(key, "enabled")) {
        if (parse_bool_value(value, &boolean) == 0) options->enabled = boolean;
        else log_line("config: invalid enabled=%s", value);
    } else if (*key != '\0') {
        log_line("config: unknown key %s", key);
    }
}

static void load_config(struct daemon_options *options)
{
    FILE *file;
    char line[512];

    if (!options->config_path || !options->config_path[0]) return;
    file = fopen(options->config_path, "r");
    if (!file) {
        if (errno != ENOENT) {
            log_line("config: cannot open %s: %s", options->config_path,
                     strerror(errno));
        }
        return;
    }
    while (fgets(line, sizeof(line), file)) {
        char *comment = strchr(line, '#');
        char *equals;
        char *key;
        char *value;
        if (comment) *comment = '\0';
        key = trim(line);
        if (*key == '\0') continue;
        equals = strchr(key, '=');
        if (!equals) {
            log_line("config: malformed line: %s", key);
            continue;
        }
        *equals = '\0';
        value = trim(equals + 1);
        key = trim(key);
        apply_config_value(options, key, value);
    }
    fclose(file);
}

static int claim_write(int value)
{
    int input = value;
    return sysctlbyname(CLAIM_SYSCTL, NULL, NULL, &input, sizeof(input));
}

static void add_stats(const struct pogo_scroll_event *events, size_t count,
                      unsigned long *direct_events,
                      unsigned long *momentum_events,
                      long long *direct_points, long long *momentum_points)
{
    size_t i;
    for (i = 0; i < count; ++i) {
        if (events[i].kind == POGO_SCROLL_EVENT_DIRECT_BEGIN ||
            events[i].kind == POGO_SCROLL_EVENT_DIRECT_CHANGE ||
            events[i].kind == POGO_SCROLL_EVENT_DIRECT_END) {
            ++*direct_events;
            *direct_points += (long long)events[i].dx + (long long)events[i].dy;
        } else {
            ++*momentum_events;
            *momentum_points += (long long)events[i].dx + (long long)events[i].dy;
        }
    }
}

int main(int argc, char **argv)
{
    struct daemon_options options;
    struct tb710fu_pogo_wire *wire = NULL;
    struct pogo_scroll_cg cg;
    struct sigaction action;
    uint64_t last_renew = 0;
    uint64_t last_loop = 0;
    uint64_t last_new_sample = 0;
    uint64_t last_stats = 0;
    uint64_t last_pref_poll = 0;
    uint32_t last_published = 0;
    uint32_t last_generation = 0;
    int have_generation = 0;
    int have_published = 0;
    int claimed = 0;
    int wrote_claim = 0;
    int natural;
    int feed_enabled;
    int exit_status = 0;
    unsigned long stat_samples = 0;
    unsigned long stat_direct_events = 0;
    unsigned long stat_momentum_events = 0;
    long long stat_direct_points = 0;
    long long stat_momentum_points = 0;
    size_t wire_size;
    int i;

    memset(&cg, 0, sizeof(cg));
    pogo_scroll_config_defaults(&options.scroll);
    options.enabled = 1;
    options.invert_mode = 0;
    options.config_path = DEFAULT_CONFIG;
    options.dry_run = 0;
    options.verbose = 0;
    options.request_access = 0;

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--config") && i + 1 < argc) {
            options.config_path = argv[++i];
        } else if (!strcmp(argv[i], "--dry-run")) {
            options.dry_run = 1;
            options.verbose = 1;
        } else if (!strcmp(argv[i], "--verbose")) {
            options.verbose = 1;
        } else if (!strcmp(argv[i], "--request-access")) {
            options.request_access = 1;
        } else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            print_usage(argv[0]);
            return 0;
        } else {
            log_line("unknown argument %s", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    if (options.request_access) {
        pogo_scroll_cg_request_post_event_access();
        log_line("requested post-event permission; preflight=%d",
                 pogo_scroll_cg_post_event_access());
        (void)system("/usr/bin/open 'x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility'");
        return 0;
    }

    load_config(&options);
    if (!options.enabled) {
        log_line("disabled by config");
        return 0;
    }

    natural = pogo_scroll_cg_natural_scrolling();
    if (options.invert_mode == 0) {
        options.scroll.invert_direction = natural == 0 ? 1 : 0;
    } else {
        options.scroll.invert_direction = options.invert_mode == 1 ? 1 : 0;
    }
    log_line("start config=%s enabled=1 dry_run=%d verbose=%d base_gain=%.4f "
             "accel_gain=%.4f accel_ref=%.1f deadzone=%.1f momentum_start=%.1f "
             "momentum_stop=%.1f momentum_decay=%.3f lift_grace=%.3f "
             "natural=%d invert=%d preflight=%d",
             options.config_path, options.dry_run, options.verbose,
             options.scroll.base_gain, options.scroll.accel_gain,
             options.scroll.accel_reference, options.scroll.deadzone_raw,
             options.scroll.momentum_start, options.scroll.momentum_stop,
             options.scroll.momentum_decay, options.scroll.lift_grace,
             natural, options.scroll.invert_direction,
             pogo_scroll_cg_post_event_access());

    if (!options.dry_run && !pogo_scroll_cg_post_event_access()) {
        log_line("post-event permission missing. Run this app once with "
                 "--request-access, then enable 'TB710FU Pogo Scroll' under "
                 "Privacy & Security > Device Control and Data Access (this "
                 "macOS build) or System & App Protection Override (macOS "
                 "27.3 final). The process must be restarted after granting.");
        return 1;
    }

    wire_size = sizeof(*wire);
    if (sysctlbyname(WIRE_SYSCTL, NULL, &wire_size, NULL, 0) != 0) {
        if (errno == ENOENT) {
            log_line("kernel telemetry %s is unavailable (old kernel); "
                     "leaving the HID scroll path in charge", WIRE_SYSCTL);
            return 0;
        }
        log_line("cannot query %s: %s", WIRE_SYSCTL, strerror(errno));
        return 1;
    }
    if (wire_size != sizeof(*wire)) {
        log_line("kernel telemetry size %zu != expected %zu", wire_size,
                 sizeof(*wire));
        return 1;
    }
    wire = malloc(sizeof(*wire));
    if (!wire) {
        log_line("out of memory");
        return 1;
    }

    if (!options.dry_run) {
        if (pogo_scroll_cg_open(&cg) != 0) {
            log_line("cannot create CGEventSource");
            free(wire);
            return 1;
        }
    }

    memset(&action, 0, sizeof(action));
    action.sa_handler = on_signal;
    sigemptyset(&action.sa_mask);
    (void)sigaction(SIGTERM, &action, NULL);
    (void)sigaction(SIGINT, &action, NULL);
    (void)signal(SIGPIPE, SIG_IGN);

    {
        struct pogo_scroll_engine engine;
        struct pogo_scroll_event events[POGO_SCROLL_MAX_EVENTS];
        pogo_scroll_engine_init(&engine, &options.scroll);
        last_loop = continuous_ns();
        last_renew = 0;
        last_stats = last_loop;
        last_pref_poll = 0;

        while (!gStop) {
            uint64_t loop_now = continuous_ns();
            uint64_t now = monotonic_ns();
            size_t length;
            int live;
            size_t event_count;
            uint32_t published;
            uint32_t delta;
            uint32_t seq;

            if (options.invert_mode == 0 &&
                loop_now - last_pref_poll >= 1000000000ull) {
                int current_natural = pogo_scroll_cg_natural_scrolling();
                last_pref_poll = loop_now;
                if (current_natural >= 0) {
                    int new_invert = current_natural == 0 ? 1 : 0;
                    if (new_invert != engine.cfg.invert_direction) {
                        event_count = pogo_scroll_engine_cancel(&engine, now, events,
                                                                POGO_SCROLL_MAX_EVENTS);
                        if (!options.dry_run) {
                            size_t k;
                            for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                        }
                        add_stats(events, event_count, &stat_direct_events,
                                  &stat_momentum_events, &stat_direct_points,
                                  &stat_momentum_points);
                        engine.cfg.invert_direction = new_invert;
                        options.scroll.invert_direction = new_invert;
                        have_published = 0;
                        if (options.verbose) {
                            log_line("natural scrolling changed; invert=%d", new_invert);
                        }
                    }
                }
            }

            if (loop_now > last_loop + STALL_NS) {
                event_count = pogo_scroll_engine_cancel(&engine, now, events,
                                                        POGO_SCROLL_MAX_EVENTS);
                if (!options.dry_run) {
                    size_t k;
                    for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                }
                add_stats(events, event_count, &stat_direct_events,
                          &stat_momentum_events, &stat_direct_points,
                          &stat_momentum_points);
                have_published = 0;
                if (options.verbose) {
                    log_line("loop stalled for %llu ms; cancelled open phases and re-anchored",
                             (unsigned long long)((loop_now - last_loop) / 1000000ull));
                }
            }
            last_loop = loop_now;

            if (!options.dry_run && (last_renew == 0 ||
                                     loop_now - last_renew >= DEFAULT_CLAIM_RENEW_NS)) {
                if (claim_write(1) != 0) {
                    log_line("cannot renew %s: %s", CLAIM_SYSCTL, strerror(errno));
                    if (errno == ENOENT) {
                        exit_status = 0;
                        break;
                    }
                    exit_status = 1;
                    break;
                }
                last_renew = loop_now;
                if (!wrote_claim) {
                    wrote_claim = 1;
                    if (options.verbose) log_line("scroll lease requested");
                }
            }

            length = sizeof(*wire);
            if (sysctlbyname(WIRE_SYSCTL, wire, &length, NULL, 0) != 0) {
                log_line("cannot read %s: %s", WIRE_SYSCTL, strerror(errno));
                if (errno == ENOENT) {
                    exit_status = 0;
                    break;
                }
                sleep_ns(LOOP_SLEEP_NS);
                continue;
            }
            if (length != sizeof(*wire) ||
                wire->magic != TB710FU_POGO_WIRE_MAGIC ||
                wire->version != TB710FU_POGO_WIRE_VERSION ||
                wire->sample_size != sizeof(struct tb710fu_pogo_sample) ||
                wire->capacity != TB710FU_POGO_WIRE_CAPACITY) {
                log_line("kernel telemetry ABI mismatch (magic=0x%08x version=%u "
                         "sample=%u capacity=%u length=%zu)",
                         wire->magic, wire->version, wire->sample_size,
                         wire->capacity, length);
                exit_status = 1;
                break;
            }

            if (have_generation && wire->generation != last_generation) {
                event_count = pogo_scroll_engine_cancel(&engine, now, events,
                                                        POGO_SCROLL_MAX_EVENTS);
                if (!options.dry_run) {
                    size_t k;
                    for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                }
                add_stats(events, event_count, &stat_direct_events,
                          &stat_momentum_events, &stat_direct_points,
                          &stat_momentum_points);
                have_published = 0;
                if (options.verbose) {
                    log_line("Pogo generation %u -> %u; re-anchored",
                             last_generation, wire->generation);
                }
            }
            last_generation = wire->generation;
            have_generation = 1;

            live = (wire->flags & TB710FU_POGO_WIRE_FLAG_CLAIM_ACTIVE) != 0;
            if (options.dry_run) {
                feed_enabled = 1;
            } else {
                if (live != claimed) {
                    if (!live) {
                        event_count = pogo_scroll_engine_cancel(&engine, now, events,
                                                                POGO_SCROLL_MAX_EVENTS);
                        if (!options.dry_run) {
                            size_t k;
                            for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                        }
                        add_stats(events, event_count, &stat_direct_events,
                                  &stat_momentum_events, &stat_direct_points,
                                  &stat_momentum_points);
                        if (options.verbose) log_line("scroll lease lost; kernel HID path active");
                        last_renew = 0;
                    } else if (options.verbose) {
                        log_line("scroll lease active");
                    }
                    claimed = live;
                    have_published = 0;
                }
                feed_enabled = claimed;
            }

            if (feed_enabled) {
                if (!have_published) {
                    last_published = wire->published;
                    have_published = 1;
                    last_new_sample = loop_now;
                }
                published = wire->published;
                delta = published - last_published;
                if (delta > wire->capacity) {
                    event_count = pogo_scroll_engine_cancel(&engine, now, events,
                                                            POGO_SCROLL_MAX_EVENTS);
                    if (!options.dry_run) {
                        size_t k;
                        for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                    }
                    add_stats(events, event_count, &stat_direct_events,
                              &stat_momentum_events, &stat_direct_points,
                              &stat_momentum_points);
                    if (options.verbose) {
                        log_line("telemetry overrun (%u new samples, capacity %u); dropped",
                                 delta, wire->capacity);
                    }
                    last_published = published;
                    last_new_sample = loop_now;
                    delta = 0;
                }
                for (seq = last_published + 1u; seq != published + 1u; ++seq) {
                    const struct tb710fu_pogo_sample *sample =
                        &wire->samples[(seq - 1u) % wire->capacity];
                    if (sample->seq != seq) {
                        event_count = pogo_scroll_engine_cancel(&engine, sample->time_ns,
                                                                events, POGO_SCROLL_MAX_EVENTS);
                        if (!options.dry_run) {
                            size_t k;
                            for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                        }
                        add_stats(events, event_count, &stat_direct_events,
                                  &stat_momentum_events, &stat_direct_points,
                                  &stat_momentum_points);
                        if (options.verbose) {
                            log_line("bad sample seq %u at ring slot %u; re-anchored",
                                     sample->seq, (seq - 1u) % wire->capacity);
                        }
                        last_published = seq;
                        last_new_sample = loop_now;
                        break;
                    }
                    event_count = pogo_scroll_engine_feed(&engine, sample->time_ns,
                                                          sample, events,
                                                          POGO_SCROLL_MAX_EVENTS);
                    if (!options.dry_run) {
                        size_t k;
                        for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                    }
                    add_stats(events, event_count, &stat_direct_events,
                              &stat_momentum_events, &stat_direct_points,
                              &stat_momentum_points);
                    ++stat_samples;
                    last_published = seq;
                    last_new_sample = loop_now;
                }

                event_count = pogo_scroll_engine_tick(&engine, now, events,
                                                       POGO_SCROLL_MAX_EVENTS);
                if (!options.dry_run) {
                    size_t k;
                    for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                }
                add_stats(events, event_count, &stat_direct_events,
                          &stat_momentum_events, &stat_direct_points,
                          &stat_momentum_points);

                if (engine.direct_open &&
                    loop_now > last_new_sample + DIRECT_IDLE_CANCEL_NS) {
                    event_count = pogo_scroll_engine_cancel(&engine, now, events,
                                                            POGO_SCROLL_MAX_EVENTS);
                    if (!options.dry_run) {
                        size_t k;
                        for (k = 0; k < event_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
                    }
                    add_stats(events, event_count, &stat_direct_events,
                              &stat_momentum_events, &stat_direct_points,
                              &stat_momentum_points);
                    if (options.verbose) log_line("direct gesture idle; ended");
                }
            }

            if (options.verbose && loop_now - last_stats >= 2000000000ull) {
                log_line("stats: samples=%lu direct_events=%lu momentum_events=%lu "
                         "direct_pts=%lld momentum_pts=%lld claimed=%d",
                         stat_samples, stat_direct_events, stat_momentum_events,
                         stat_direct_points, stat_momentum_points, claimed);
                stat_samples = 0;
                stat_direct_events = 0;
                stat_momentum_events = 0;
                stat_direct_points = 0;
                stat_momentum_points = 0;
                last_stats = loop_now;
            }

            sleep_ns(LOOP_SLEEP_NS);
        }

        {
            size_t final_count = pogo_scroll_engine_cancel(
                &engine, monotonic_ns(), events, POGO_SCROLL_MAX_EVENTS);
            if (!options.dry_run) {
                size_t k;
                for (k = 0; k < final_count; ++k) pogo_scroll_cg_post(&cg, &events[k]);
            }
        }
    }

    if (!options.dry_run) {
        if (wrote_claim && claim_write(0) != 0) {
            log_line("could not release scroll lease: %s", strerror(errno));
        }
        pogo_scroll_cg_close(&cg);
    }
    free(wire);
    log_line("exit (%d)", exit_status);
    return exit_status;
}
