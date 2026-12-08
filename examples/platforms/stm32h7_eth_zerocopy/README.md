# STM32H7 Zero-Copy Ethernet + MPU + D-Cache + CRCv2 Showcase

Reference bare-metal integration of `v1.0.0` `odx_link_t` (`dgram + pipe`) for `STM32H7xx` microcontrollers using D-Cache coherency and DMA descriptors inside `D2 SRAM2` (`0x30040000`).

## Key Components
- [`stm32h743_eth_sram2.ld`](stm32h743_eth_sram2.ld) — maps `.RxDecripSection` / `.TxDecripSection` into the non-cacheable `0x30040000` MPU window and aligns `.RxPoolSection` / `.TxPoolSection` buffers on `32 B` cache-line boundaries.
- [`stm32h7_mpu_dcache_lwip.h`](stm32h7_mpu_dcache_lwip.h) — configures ST AN4838 MPU regions, performs 32-byte aligned `odx_stm32h7_dcache_clean_aligned32` / `invalidate_aligned32` calls, and manages static zero-alloc `pbuf_custom` descriptors (`-DODX_TARGET_STM32H7=1` or self-contained host CI simulation). Verified in CI by [`test_stm32h7_showcase_mock.c`](../../../tests/test_stm32h7_showcase_mock.c).
- [`stm32h7_eth_zerocopy_demo.c`](stm32h7_eth_zerocopy_demo.c) — end-to-end `v1.0.0` `odx_link_t` demonstration (`odx_link_param_bind_f32`, `odx_link_cmd_bind`, `odx_link_stream_f32`, `odx_link_log`) with `ordatrix::crc_stm32` hardware acceleration.
