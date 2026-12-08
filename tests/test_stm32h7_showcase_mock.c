/* SPDX-License-Identifier: Apache-2.0 */
#include <stdalign.h>
#include <stdint.h>
#include <string.h>

#include "stm32h7_mpu_dcache_lwip.h"
#include "unity.h"

static uint32_t g_mpu_disable_calls;
static uint32_t g_mpu_enable_calls;
static uint32_t g_mpu_enable_ctrl;
static MPU_Region_InitTypeDef g_mpu_regions[4];
static uint32_t g_mpu_region_calls;
static uint32_t g_dsb_calls;
static uint32_t g_isb_calls;
static uint32_t *g_last_clean_addr;
static int32_t g_last_clean_sz;
static uint32_t *g_last_inv_addr;
static int32_t g_last_inv_sz;
static bool g_fail_pbuf_alloc;

void HAL_MPU_Disable(void) { g_mpu_disable_calls++; }
void HAL_MPU_ConfigRegion(const MPU_Region_InitTypeDef *mpu_init) {
    if (g_mpu_region_calls < 4U) { g_mpu_regions[g_mpu_region_calls] = *mpu_init; }
    g_mpu_region_calls++;
}
void HAL_MPU_Enable(uint32_t mpu_control) {
    g_mpu_enable_calls++;
    g_mpu_enable_ctrl = mpu_control;
}
void __DSB(void) { g_dsb_calls++; }
void __ISB(void) { g_isb_calls++; }
void SCB_CleanDCache_by_Addr(uint32_t *addr, int32_t dsize) {
    g_last_clean_addr = addr;
    g_last_clean_sz = dsize;
}
void SCB_InvalidateDCache_by_Addr(uint32_t *addr, int32_t dsize) {
    g_last_inv_addr = addr;
    g_last_inv_sz = dsize;
}
struct pbuf *pbuf_alloced_custom(pbuf_layer l, uint16_t length, pbuf_type type, struct pbuf_custom *p,
                                 void *payload_mem, uint16_t payload_mem_len) {
    (void)l;
    (void)type;
    (void)payload_mem_len;
    if (g_fail_pbuf_alloc || (p == NULL)) { return NULL; }
    p->pbuf.payload = payload_mem;
    p->pbuf.len = length;
    p->pbuf.tot_len = length;
    return &p->pbuf;
}
uint8_t pbuf_free(struct pbuf *p) {
    if (p == NULL) { return 0U; }
    struct pbuf_custom *pc = (struct pbuf_custom *)(void *)p;
    if (pc->custom_free_function != NULL) { pc->custom_free_function(p); }
    return 1U;
}

void setUp(void) {
    g_mpu_disable_calls = g_mpu_enable_calls = g_mpu_enable_ctrl = 0U;
    g_mpu_region_calls = g_dsb_calls = g_isb_calls = 0U;
    memset(g_mpu_regions, 0, sizeof(g_mpu_regions));
    g_last_clean_addr = g_last_inv_addr = NULL;
    g_last_clean_sz = g_last_inv_sz = 0;
    g_fail_pbuf_alloc = false;
}
void tearDown(void) {}

static void test_mpu_and_dcache_alignment(void) {
    odx_stm32h7_hw_stats_t st = {0};
    odx_stm32h7_mpu_config(&st);
    TEST_ASSERT_TRUE(st.mpu_configured);
    TEST_ASSERT_EQUAL_UINT32(1U, g_mpu_disable_calls);
    TEST_ASSERT_EQUAL_UINT32(2U, g_mpu_region_calls);
    TEST_ASSERT_EQUAL_UINT32(0x30040000U, g_mpu_regions[0].BaseAddress);
    TEST_ASSERT_EQUAL_UINT8(MPU_ACCESS_CACHEABLE, g_mpu_regions[0].IsCacheable);
    TEST_ASSERT_EQUAL_UINT8(MPU_ACCESS_NOT_CACHEABLE, g_mpu_regions[1].IsCacheable);
    TEST_ASSERT_EQUAL_UINT8(MPU_ACCESS_SHAREABLE, g_mpu_regions[1].IsShareable);
    TEST_ASSERT_EQUAL_UINT32(1U, g_mpu_enable_calls);
    TEST_ASSERT_EQUAL_UINT32(MPU_PRIVILEGED_DEFAULT, g_mpu_enable_ctrl);
    TEST_ASSERT_EQUAL_UINT32(2U, g_dsb_calls);
    TEST_ASSERT_EQUAL_UINT32(1U, g_isb_calls);

    alignas(32) uint8_t buf[96];
    odx_stm32h7_dcache_clean_aligned32(&st, NULL, 16U);
    odx_stm32h7_dcache_clean_aligned32(&st, buf, 0U);
    TEST_ASSERT_EQUAL_UINT32(0U, st.cache_cleans);

    odx_stm32h7_dcache_clean_aligned32(&st, buf + 3U, 10U);
    TEST_ASSERT_EQUAL_PTR((void *)buf, (void *)g_last_clean_addr);
    TEST_ASSERT_EQUAL_INT32(32, g_last_clean_sz);
    TEST_ASSERT_EQUAL_UINT32(1U, st.cache_cleans);

    odx_stm32h7_dcache_invalidate_aligned32(&st, buf + 31U, 3U);
    TEST_ASSERT_EQUAL_PTR((void *)buf, (void *)g_last_inv_addr);
    TEST_ASSERT_EQUAL_INT32(64, g_last_inv_sz);
    TEST_ASSERT_EQUAL_UINT32(1U, st.cache_invalidates);
}

static void test_zerocopy_ring_and_lwip_pbuf(void) {
    static alignas(32) odx_stm32h7_dma_desc_t tx_d[ODX_STM32H7_RING_COUNT];
    static alignas(32) odx_stm32h7_dma_desc_t rx_d[ODX_STM32H7_RING_COUNT];
    static alignas(32) uint8_t tx_pool[ODX_STM32H7_RING_COUNT][ODX_STM32H7_POOL_SLOT_SZ];
    static alignas(32) uint8_t rx_pool[ODX_STM32H7_RING_COUNT][ODX_STM32H7_POOL_SLOT_SZ];
    odx_stm32h7_eth_ring_t tx_ring, rx_ring;
    odx_stm32h7_eth_ring_init(&tx_ring, tx_d, rx_d, tx_pool, rx_pool);
    odx_stm32h7_eth_ring_init(&rx_ring, tx_d, rx_d, tx_pool, rx_pool);

    const uint8_t msg[8] = {0x4FU, 0x44U, 0x58U, 1U, 2U, 3U, 4U, 5U};
    TEST_ASSERT_FALSE(odx_stm32h7_eth_dma_deliver(NULL, &rx_ring, true, msg, 8U));
    TEST_ASSERT_FALSE(odx_stm32h7_eth_dma_deliver(&tx_ring, &rx_ring, true, msg, ODX_STM32H7_POOL_SLOT_SZ + 1U));
    TEST_ASSERT_TRUE(odx_stm32h7_eth_dma_deliver(&tx_ring, &rx_ring, true, msg, 8U));
    TEST_ASSERT_EQUAL_UINT32(0U, rx_ring.rx_desc[0].own);

    g_fail_pbuf_alloc = true;
    TEST_ASSERT_NULL(odx_stm32h7_pbuf_alloc_rx(&rx_ring, 0U, 8U));
    TEST_ASSERT_FALSE(rx_ring.rx_pbuf_in_use[0]);

    g_fail_pbuf_alloc = false;
    odx_stm32h7_rx_pbuf_t *rp = odx_stm32h7_pbuf_alloc_rx(&rx_ring, 0U, 8U);
    TEST_ASSERT_NOT_NULL(rp);
    TEST_ASSERT_EQUAL_PTR((void *)rx_pool[0], rp->p.pbuf.payload);
    TEST_ASSERT_EQUAL_UINT16(8U, rp->p.pbuf.len);
    TEST_ASSERT_NULL(odx_stm32h7_pbuf_alloc_rx(&rx_ring, 0U, 8U));

    odx_stm32h7_pbuf_free_rx(rp);
    TEST_ASSERT_FALSE(rx_ring.rx_pbuf_in_use[0]);
    TEST_ASSERT_EQUAL_UINT32(1U, rx_ring.stats.pbuf_recycled);
    TEST_ASSERT_EQUAL_UINT32(1U, rx_ring.rx_desc[0].own);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_mpu_and_dcache_alignment);
    RUN_TEST(test_zerocopy_ring_and_lwip_pbuf);
    return UNITY_END();
}
