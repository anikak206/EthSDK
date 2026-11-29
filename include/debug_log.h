/* debug_log.h - small, dependency-free log level filter for FAE debugging.
 *
 * Filtering is global and single-threaded on purpose: the simulator is a
 * deterministic userspace model, and a tiny logger keeps support bundles easy
 * to read. Set ETHSDK_LOG_LEVEL=TRACE (or pass --level in fae_debug) to get a
 * full timeline; the default is WARN so normal tests stay quiet.
 */
#ifndef ETHSDK_DEBUG_LOG_H
#define ETHSDK_DEBUG_LOG_H

#include <stdio.h>

typedef enum {
    DBG_ERROR = 0,
    DBG_WARN  = 1,
    DBG_INFO  = 2,
    DBG_DEBUG = 3,
    DBG_TRACE = 4,
    DBG_OFF   = 5
} dbg_level;

void dbg_set_level(dbg_level level);
dbg_level dbg_get_level(void);
/* Accepts error/warn/info/debug/trace/off (case-insensitive). -1 if unknown. */
int dbg_level_from_string(const char *name);
const char *dbg_level_name(dbg_level level);
/* Reads ETHSDK_LOG_LEVEL once if the level has not been set explicitly. */
void dbg_init_from_env(void);
/* Redirect output for tests; NULL restores stderr. */
void dbg_set_output(FILE *out);
void dbg_log(dbg_level level, const char *module, const char *fmt, ...);

/* C11 variadic macros: callers supply module, format and any arguments. */
#define ETH_LOG_ERROR(...) dbg_log(DBG_ERROR, __VA_ARGS__)
#define ETH_LOG_WARN(...)  dbg_log(DBG_WARN, __VA_ARGS__)
#define ETH_LOG_INFO(...)  dbg_log(DBG_INFO, __VA_ARGS__)
#define ETH_LOG_DEBUG(...) dbg_log(DBG_DEBUG, __VA_ARGS__)
#define ETH_LOG_TRACE(...) dbg_log(DBG_TRACE, __VA_ARGS__)

#endif /* ETHSDK_DEBUG_LOG_H */
