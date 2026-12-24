// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/*
 * perf — per-stage timing samples for throughput work.
 *
 * A component declares an instance: a slot array, a matching name table, and
 * a `struct perf` binding them under a report prefix. Probes bracket a code
 * stage with PERF_T0/PERF_ADD, accumulating {count, µs sum, µs max} per slot
 * from the 1 MHz system timer (timing.h get_time()). perf_report()
 * prints every active slot as a delta since the previous report and rezeroes
 * it — call it from the component's own periodic context (~2 s works well).
 *
 * Probes compile to nothing below the PROFILE tier. The reporter itself lives
 * in libcommon.a gated on DEBUG_SINK, not on PROFILE, so emu68-common may sit at
 * a lower tier than the component calling perf_report() (e.g. TIER=off
 * PROFILE=lwip-amiga) without leaving an undefined symbol behind.
 *
 * The framework is instance-based so ROM-able drivers can use it: embed the
 * counters and the instance in the unit/device context — no writable
 * globals. The name table and prefix are rodata.
 *
 *   struct MyUnit {
 *       ...
 *       struct perf_counter mu_PerfSlots[MYP_SLOT_COUNT]; // zeroed at init
 *       struct perf mu_Perf;                              // bound at init
 *   };
 *   unit->mu_Perf = (struct perf){ unit->mu_Timer, "myprof", my_slot_names,
 *                                  unit->mu_PerfSlots, MYP_SLOT_COUNT };
 *   ...
 *   PERF_T0(&unit->mu_Perf, t0);
 *   do_stage();
 *   PERF_ADD(&unit->mu_Perf, MYP_STAGE, t0);
 *
 * Sampled probes, PERF_T0_IF/PERF_ADD_IF, time a stage only while a condition
 * holds: for a path too hot to time on every pass, since each get_time() is
 * an uncached read of the SoC timer (about half a microsecond on a CM4). The
 * condition is evaluated by both probes, so it must not change between them.
 * PERF_ADD_HIST_IF closes such a probe and also bins the stage's time in a
 * perf_hist (below).
 *
 * Counters are plain read-modify-write: each hot slot is expected to have a
 * single writer task, on the 68k each update is one instruction, and a race
 * would only lose a sample — no locking is worth it here.
 *
 * Report line format (parsed by scripts/perf-report.py — keep it stable):
 *   [<prefix>] <name>: n=<count> sum=<us>us avg=<x>.<y>us max=<us>us
 */

#ifndef _PERF_H
#define _PERF_H

#include <types.h>

struct system_timer; /* timing.h */

struct perf_counter {
	u32 pc_count;
	u32 pc_sum_us;
	u32 pc_max_us;
};

struct perf {
	const struct system_timer *pf_timer; /* the clock of its probes */
	const char *pf_prefix;         /* report tag, e.g. "nsprof" */
	const char *const *pf_names;   /* pf_nslots entries, rodata */
	struct perf_counter *pf_slots; /* caller-owned, zero-initialized */
	u32 pf_nslots;
};

#ifdef PROFILE

#include <timing.h>

/* Returns the stage's time, in µs, for PERF_ADD_HIST_IF to bin. */
static inline u32 perf_add(struct perf *pf, u32 slot, u32 t0)
{
	u32 dt = get_time(pf->pf_timer) - t0;
	struct perf_counter *c = &pf->pf_slots[slot];
	c->pc_count++;
	c->pc_sum_us += dt;
	if (dt > c->pc_max_us)
		c->pc_max_us = dt;
	return dt;
}

#define PERF_T0(pf, var)        u32 var = get_time((pf)->pf_timer)
#define PERF_ADD(pf, slot, var) perf_add((pf), (u32)(slot), (var))
#define PERF_T0_IF(pf, var, cond)        u32 var = (cond) ? get_time((pf)->pf_timer) : 0
#define PERF_ADD_IF(pf, slot, var, cond) do { if (cond) perf_add((pf), (u32)(slot), (var)); } while (0)

#else /* !PROFILE */

#define PERF_T0(pf, var)        do {} while (0)
#define PERF_ADD(pf, slot, var) do {} while (0)
#define PERF_T0_IF(pf, var, cond)        do { (void)(cond); } while (0)
#define PERF_ADD_IF(pf, slot, var, cond) do { (void)(cond); } while (0)

#endif /* PROFILE */

/*
 * Print + zero every active slot (delta reporting). Cold path (perf.c).
 * Declared for PROFILE-tier callers and for perf.c itself (PERF_IMPL), which is
 * built whenever a sink exists so the symbol is there for any caller — see the
 * tier note at the top. Below the PROFILE tier the call vanishes at the caller.
 */
#if defined(PROFILE) || defined(PERF_IMPL)
void perf_report(struct perf *pf);
#else
#define perf_report(pf)         do { (void)(pf); } while (0)
#endif

/*
 * perf_hist — a value distribution beside the timing slots, for the questions a
 * count, a sum and a maximum cannot answer (how many frames does one interrupt
 * find, how long between two of them). Fixed buckets with caller-chosen bounds;
 * ownership as for struct perf: bounds and names are rodata, the buckets live in
 * the caller's context (ROM-able), are written under PROFILE only and keep their
 * storage in every tier. perf_hist_report() prints one line,
 *   [<prefix>] hist <name>: n=<samples> <=<bound>:<count> ... ><last bound>:<count>
 * with empty buckets left out, and rezeroes. The line deliberately does not
 * match perf_report's grammar, so the reducer ignores it.
 */
struct perf_hist {
	const char *ph_prefix;  /* report tag, the component's perf prefix */
	const char *ph_name;
	const u32 *ph_bounds;   /* ph_nbounds ascending inclusive upper bounds, rodata */
	u32 *ph_buckets;        /* caller-owned, zero-initialized: ph_nbounds + 1, the last one open */
	u32 ph_nbounds;
};

#ifdef PROFILE

static inline void perf_hist_add(struct perf_hist *ph, u32 value)
{
	u32 i = 0;
	while (i < ph->ph_nbounds && value > ph->ph_bounds[i])
		i++;
	ph->ph_buckets[i]++;
}

#define PERF_HIST_ADD(ph, value) perf_hist_add((ph), (u32)(value))
/* PERF_ADD_IF that also bins the stage's time, in µs, in the histogram ph */
#define PERF_ADD_HIST_IF(pf, slot, var, cond, ph) \
	do { if (cond) perf_hist_add((ph), perf_add((pf), (u32)(slot), (var))); } while (0)

#else /* !PROFILE */

#define PERF_HIST_ADD(ph, value) do {} while (0)
#define PERF_ADD_HIST_IF(pf, slot, var, cond, ph) do { (void)(cond); } while (0)

#endif /* PROFILE */

#if defined(PROFILE) || defined(PERF_IMPL)
void perf_hist_report(struct perf_hist *ph);
#else
#define perf_hist_report(ph)    do { (void)(ph); } while (0)
#endif

/*
 * lock_prof — a SignalSemaphore wait/hold profiler, built on the perf slots
 * above. A self-contained instance: it owns a two-slot perf report ("lockwait",
 * "lockhold") so a component reports its core lock through the same
 * perf_report()/scripts/perf-report.py path as its stage timings. Only the
 * outermost hold is timed (ss_NestCount), so recursive re-entry does not
 * double-count; the wait/hold counter updates run while the lock is held, so
 * they need no atomicity of their own.
 *
 * ROM-able: embed the struct in the unit/device context (all mutable state is
 * caller-owned); the name table and prefix are rodata.
 *
 *   struct MyUnit { ...; struct lock_prof mu_LockProf; };
 *   lock_prof_init(&unit->mu_LockProf, unit->mu_Timer, "mydev"); // once, after InitSemaphore
 *   lock_prof_obtain(&unit->mu_LockProf, &sem);     // instead of ObtainSemaphore
 *   ... work ...
 *   lock_prof_release(&unit->mu_LockProf, &sem);    // instead of ReleaseSemaphore
 *   lock_prof_report(&unit->mu_LockProf);           // from the periodic report
 */
enum { LOCKPROF_WAIT, LOCKPROF_HOLD, LOCKPROF_NSLOTS };
extern const char *const lock_prof_names[LOCKPROF_NSLOTS]; /* rodata, perf.c */

struct lock_prof {
	struct perf         lp_perf;                   /* self-contained instance */
	struct perf_counter lp_slots[LOCKPROF_NSLOTS]; /* caller-owned, zeroed */
	u32                 lp_hold_t0;                /* outermost hold start */
};

#ifdef PROFILE

static inline void lock_prof_init(struct lock_prof *lp, const struct system_timer *timer, const char *prefix)
{
	lp->lp_perf.pf_timer  = timer;
	lp->lp_perf.pf_prefix = prefix;
	lp->lp_perf.pf_names  = lock_prof_names;
	lp->lp_perf.pf_slots  = lp->lp_slots;
	lp->lp_perf.pf_nslots = LOCKPROF_NSLOTS;
}

/* Obtain @s and time the outermost acquire-wait; on the outermost hold start
 * the hold clock. Macro so the exec call expands at the caller (see above). */
#define lock_prof_obtain(lp, s)                                             \
	do {                                                                    \
		u32 _lp_wait_t0 = get_time((lp)->lp_perf.pf_timer);                 \
		ObtainSemaphore(s);                                                 \
		if ((s)->ss_NestCount == 1) {                                       \
			perf_add(&(lp)->lp_perf, LOCKPROF_WAIT, _lp_wait_t0);           \
			(lp)->lp_hold_t0 = get_time((lp)->lp_perf.pf_timer);            \
		}                                                                   \
	} while (0)

/* Record the outermost hold, then release @s. */
#define lock_prof_release(lp, s)                                            \
	do {                                                                    \
		if ((s)->ss_NestCount == 1)                                         \
			perf_add(&(lp)->lp_perf, LOCKPROF_HOLD, (lp)->lp_hold_t0);      \
		ReleaseSemaphore(s);                                                \
	} while (0)

static inline void lock_prof_report(struct lock_prof *lp)
{
	perf_report(&lp->lp_perf);
}

#else /* !PROFILE — the macros still perform the real lock */

static inline void lock_prof_init(struct lock_prof *lp, const struct system_timer *timer, const char *prefix)
{
	(void)lp;
	(void)timer;
	(void)prefix;
}
#define lock_prof_obtain(lp, s)  do { (void)(lp); ObtainSemaphore(s); } while (0)
#define lock_prof_release(lp, s) do { (void)(lp); ReleaseSemaphore(s); } while (0)
static inline void lock_prof_report(struct lock_prof *lp)
{
	(void)lp;
}

#endif /* PROFILE */

#endif /* _PERF_H */
