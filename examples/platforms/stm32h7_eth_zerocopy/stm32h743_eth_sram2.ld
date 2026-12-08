/* SPDX-License-Identifier: Apache-2.0 */
/*
 * STM32H743/H753 D2-Domain SRAM2 Ethernet DMA & LwIP Zero-Copy Pool Linker Snippet
 * Place inside SECTIONS { ... } after standard .data / .bss definitions.
 */

MEMORY
{
    FLASH    (rx)  : ORIGIN = 0x08000000, LENGTH = 2048K
    DTCMRAM  (xrw) : ORIGIN = 0x20000000, LENGTH = 128K
    RAM_D1   (xrw) : ORIGIN = 0x24000000, LENGTH = 512K
    RAM_D2   (xrw) : ORIGIN = 0x30000000, LENGTH = 256K
    ETH_DESC (xrw) : ORIGIN = 0x30040000, LENGTH = 1K
    ETH_POOL (xrw) : ORIGIN = 0x30040400, LENGTH = 31K
    RAM_D3   (xrw) : ORIGIN = 0x38000000, LENGTH = 64K
}

SECTIONS
{
    /* 0x30040000 .. 0x300403FF (1 KB): MPU Shareable Device DMA Descriptors */
    .lwip_sec (NOLOAD) :
    {
        . = ALIGN(32);
        *(.RxDecripSection)
        . = ALIGN(32);
        *(.TxDecripSection)
        . = ALIGN(32);
    } >ETH_DESC
    ASSERT((ADDR(.lwip_sec) + SIZEOF(.lwip_sec)) <= 0x30040400, "ETH_DESC overflowed 1KB MPU region");

    /* 0x30040400 .. 0x30047FFF (31 KB): Write-Back Cacheable RX/TX zero-copy pools (32B aligned) */
    .eth_pools (NOLOAD) :
    {
        . = ALIGN(32);
        *(.RxPoolSection)
        . = ALIGN(32);
        *(.TxPoolSection)
        . = ALIGN(32);
    } >ETH_POOL
    ASSERT((ADDR(.eth_pools) + SIZEOF(.eth_pools)) <= 0x30048000, "ETH_POOL overflowed 32KB D2 SRAM");
}
