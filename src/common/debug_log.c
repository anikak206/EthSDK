/* debug_log.c - level-filtered stderr logger. */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "debug_log.h"

static dbg_level current_level = DBG_WARN;
static FILE *output;
static int level_from_env;

void dbg_set_level(dbg_level level)
{
    if (level >= DBG_ERROR && level <= DBG_OFF) {
        current_level = level;
    }
    level_from_env = 1; /* explicit call wins over the environment */
}

dbg_level dbg_get_level(void)
{
    return current_level;
}

int dbg_level_from_string(const char *name)
{
    static const char *const names[] = {
        "error", "warn", "info", "debug", "trace", "off"
    };
    size_t i;

    if (name == NULL) {
        return -1;
    }
    for (i = 0u; i < sizeof(names) / sizeof(names[0]); ++i) {
        size_t j = 0u;
        while (name[j] != '\0' && name[j] != '\n' && name[j] != '\r') {
            char a = name[j];
            char b = names[i][j];
            if (a >= 'A' && a <= 'Z') {
                a = (char)(a - 'A' + 'a');
            }
            if (a != b) {
                break;
            }
            ++j;
        }
        if (name[j] == '\0' || name[j] == '\n' || name[j] == '\r') {
            if (names[i][j] == '\0') {
                return (int)i;
            }
        }
    }
    return -1;
}

const char *dbg_level_name(dbg_level level)
{
    switch (level) {
    case DBG_ERROR: return "ERROR";
    case DBG_WARN:  return "WARN";
    case DBG_INFO:  return "INFO";
    case DBG_DEBUG: return "DEBUG";
    case DBG_TRACE: return "TRACE";
    case DBG_OFF:   return "OFF";
    default:        return "?";
    }
}

void dbg_init_from_env(void)
{
    const char *value;
    int parsed;

    level_from_env = 1;
    value = getenv("ETHSDK_LOG_LEVEL");
    if (value == NULL) {
        return;
    }
    parsed = dbg_level_from_string(value);
    if (parsed >= 0) {
        current_level = (dbg_level)parsed;
    }
}

void dbg_set_output(FILE *out)
{
    output = out;
}

void dbg_log(dbg_level level, const char *module, const char *fmt, ...)
{
    va_list args;
    FILE *sink;

    if (!level_from_env) {
        dbg_init_from_env();
    }
    if (level > current_level || current_level == DBG_OFF || fmt == NULL) {
        return;
    }
    sink = output != NULL ? output : stderr;
    (void)fprintf(sink, "[%-5s] %s: ", dbg_level_name(level),
                  module != NULL ? module : "-");
    va_start(args, fmt);
    (void)vfprintf(sink, fmt, args);
    va_end(args);
    (void)fputc('\n', sink);
    (void)fflush(sink);
}
