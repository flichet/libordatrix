# STM32 UART DMA + IDLE + TC RS-485 & PWM Phase-Lock Example

Register-level bare-metal reference integration combining `ordatrix::rs485` with STM32-style `USART` DMA TX/RX interrupts, `DE` retention until `TC == 1`, batched slave responses, early-boot diagnostic log capture, and hardware timer `Input Capture` PWM phase locking.

## Hardware Architecture
- **Half-Duplex RS-485 (`DE` via `GPIO BSRR`):** `uart_dma_tx_start()` asserts `DE = 1`, clears `USART_ICR_TCCF`, and starts DMA TX without dropping `DE` when DMA `NDTR` reaches `0` (`TXE = 1`). `DE` returns to `0` **only** inside the `USART_ISR_TC` interrupt via `odx_rs485_on_uart_tc()`, preventing truncation of the final stop bit on the bus.
- **Circular `DMA RX + USART_ISR_IDLE`:** incoming bytes stream into a circular DMA buffer (`NDTR` countdown). On `USART_ISR_IDLE`, half-transfer, or transfer-complete interrupts, the ISR computes `write_pos = ring_cap - DMA_CNDTR` and calls `odx_rs485_ingest_dma_ring()`.
- **Boot Log Capture Alongside Ordatrix Frames:** plain-text startup lines printed before protocol traffic are stripped of ANSI escape sequences and delivered as validated UTF-8 lines through `on_text_line` (`odx_rs485_tap_flush()`), while binary Ordatrix frames flow directly into `odx_link_t` (`0-RTT` catalog discovery, `SBO` commands, and batched slave telemetry).
- **Two-Way RS-422 Cable Delay Calibration + `TIMx` PWM Phase-Lock:** four hardware timer timestamps measure propagation delay `line_delay_ticks = ((t4 - t1) - (t3 - t2)) / 2`; slave `TIMx` `Input Capture` (`CCR1`) drives an integer PI loop trimming `TIM_ARR` (`nominal_period + trim`) to lock PWM phase within `<= 1` timer tick.

## Files
- [`stm32_rs485_hal_port.h`](stm32_rs485_hal_port.h): Register-level `USART` (`CR1`/`ISR`/`ICR`/`TDR`/`RDR`), `GPIO BSRR`, and circular `DMA` model + `odx_rs485_hw_t` callbacks.
- [`stm32_pwm_phaselock.h`](stm32_pwm_phaselock.h): Pure integer C11 two-way cable delay calibrator and `TIM_ARR` PI phase-lock controller.
- [`stm32_rs485_pwm_demo.c`](stm32_rs485_pwm_demo.c): Self-verifying end-to-end test executable registered in CTest as `example_stm32_rs485_pwm_sync`.
