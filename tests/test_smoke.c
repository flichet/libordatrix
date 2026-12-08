/* SPDX-License-Identifier: Apache-2.0 */
#include "ordatrix/ordatrix.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_version_constants(void) {
    TEST_ASSERT_EQUAL_UINT32(1U, ODX_VERSION_MAJOR);
    TEST_ASSERT_EQUAL_UINT32(0U, ODX_VERSION_MINOR);
    TEST_ASSERT_EQUAL_UINT32(0U, ODX_VERSION_PATCH);
    TEST_ASSERT_EQUAL_UINT32(1U, ODX_PROTO_VERSION);
    TEST_ASSERT_EQUAL_STRING("1.0.0", odx_version_string());
    TEST_ASSERT_EQUAL_UINT32(0x010000U, odx_version_packed());
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_version_constants);
    return UNITY_END();
}
