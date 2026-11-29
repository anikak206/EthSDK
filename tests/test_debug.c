/* Unit tests for the level-filtered FAE logger. */
#include <stdio.h>
#include <string.h>
#include "unity.h"
#include "debug_log.h"

static FILE *capture;

static void capture_text(char *buf, size_t cap)
{
    size_t n;

    rewind(capture);
    n = fread(buf, 1u, cap - 1u, capture);
    buf[n] = '\0';
}

void setUp(void)
{
    capture = tmpfile();
    TEST_ASSERT_NOT_NULL(capture);
    dbg_set_output(capture);
    dbg_set_level(DBG_DEBUG);
}

void tearDown(void)
{
    dbg_set_output(NULL); /* restore stderr */
    dbg_set_level(DBG_WARN);
    if (capture != NULL) {
        (void)fclose(capture);
        capture = NULL;
    }
}

static void test_level_names_and_parsing(void)
{
    TEST_ASSERT_EQUAL_STRING("ERROR", dbg_level_name(DBG_ERROR));
    TEST_ASSERT_EQUAL_STRING("TRACE", dbg_level_name(DBG_TRACE));
    TEST_ASSERT_EQUAL_STRING("?", dbg_level_name((dbg_level)99));

    TEST_ASSERT_EQUAL_INT(DBG_ERROR, dbg_level_from_string("error"));
    TEST_ASSERT_EQUAL_INT(DBG_WARN, dbg_level_from_string("WARN"));
    TEST_ASSERT_EQUAL_INT(DBG_INFO, dbg_level_from_string("Info\n"));
    TEST_ASSERT_EQUAL_INT(DBG_DEBUG, dbg_level_from_string("DEBUG"));
    TEST_ASSERT_EQUAL_INT(DBG_TRACE, dbg_level_from_string("trace"));
    TEST_ASSERT_EQUAL_INT(DBG_OFF, dbg_level_from_string("off"));
    TEST_ASSERT_EQUAL_INT(-1, dbg_level_from_string("verbose"));
    TEST_ASSERT_EQUAL_INT(-1, dbg_level_from_string(NULL));
}

static void test_filtering_and_format(void)
{
    char buf[512];

    ETH_LOG_ERROR("test", "boom %d", 1);
    ETH_LOG_WARN("test", "careful");
    ETH_LOG_INFO("test", "info %d", 2);
    ETH_LOG_DEBUG("test", "details");
    ETH_LOG_TRACE("test", "never printed");
    capture_text(buf, sizeof(buf));

    TEST_ASSERT_TRUE(strstr(buf, "[ERROR] test: boom 1\n") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "[WARN ] test: careful\n") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "[INFO ] test: info 2\n") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "[DEBUG] test: details\n") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "[TRACE]") == NULL);
}

static void test_lowering_level_hides_new_messages(void)
{
    char buf[512];

    dbg_set_level(DBG_INFO);
    TEST_ASSERT_EQUAL_INT(DBG_INFO, dbg_get_level());
    ETH_LOG_DEBUG("test", "hidden");
    ETH_LOG_INFO("test", "visible");
    capture_text(buf, sizeof(buf));

    TEST_ASSERT_TRUE(strstr(buf, "visible") != NULL);
    TEST_ASSERT_TRUE(strstr(buf, "hidden") == NULL);
}

static void test_off_silences_everything(void)
{
    char buf[512];

    dbg_set_level(DBG_OFF);
    ETH_LOG_ERROR("test", "silent error");
    capture_text(buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)strlen(buf));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_level_names_and_parsing);
    RUN_TEST(test_filtering_and_format);
    RUN_TEST(test_lowering_level_hides_new_messages);
    RUN_TEST(test_off_silences_everything);
    return UNITY_END();
}
