**Язык:** [English](CHANGELOG.md) | **Русский**

# История изменений

Все значимые изменения проекта **Ordatrix (`libordatrix`)** фиксируются в этом файле.

Формат основан на [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), проект следует правилам [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-07

### Добавлено
- **Формат кадра (`proto_ver = 1`) и защита «Чёрного канала» (`include/ordatrix/`, `src/`):**
  - 24-байтовый Little-Endian заголовок кадра (`odx_hdr_t`) с отдельной контрольной суммой шапки `hdr_crc8` (`CRC-8K/3` в байте `23`, полином Купмана `0xA6`, `HD = 3` до `247` бит) для `O(1)` отсева искажённых длин и ресинхронизации потока со сдвигом `+1 Б`.
  - Настраиваемый размер кадра `64 .. 4096 Б` (`512 Б` по умолчанию в ядре, `1472 / 1460 Б` для IPv4 в `adapters/socket`), расчёт накладных расходов `odx_frame_overhead()`, согласование `dgram_mtu` / `pipe_mtu` и опциональная 2-байтовая адресация на шине (`ODX_FLAG_ADDRESSED = 0x0020`, широковещательный `0xFFFF`, `0 Б` накладных расходов на линиях «точка-точка»).
  - Четыре согласуемых профиля концевого CRC Купмана/Кастаньоли (`ODX_CRC32C` по умолчанию, `ODX_CRC8_FAST`, `ODX_CRC16_K4`, `ODX_CRC32_K6`) с запретом понижения профиля, восстановлением после перезагрузки (`boot_id != 0`) и общим хуком аппаратного ускорения `io.crc`.
- **Кольцевой `Bip-Buffer` без копирования и детерминированная память:**
  - Приём кадров напрямую в кольцевом буфере приложения (`>= 2 * effective_max_frame`) с двухсегментным расчётом CRC на границе кольца (`odx_crc_compute_2seg`) и сбросом зависших неполных кадров по `rx_assembly_timeout_ms`.
  - Полное отсутствие динамической памяти (`0 malloc`), `0` изменяемых глобальных переменных, `0 Б` статической RAM и проверка `-Wstack-usage=384 -Werror` на уровнях `-Os`, `-O2` и `-O3` (`odx_session_t`: `920 Б` хост / `848 Б` ARM32; `odx_link_t`: `3 016 Б` хост / `2 520 Б` ARM32).
- **Симметричный каталог узла, маршрутизация QoS и передача буферов (`odx_link.h`, `odx_units.h`, `odx_xfer.h`):**
  - Самоописываемый `micro-CBOR` каталог параметров, потоков, команд и буферов с 64-битным хешем схемы FNV-1a (`catalog_hash` в `HELLO`) для повторного подключения за `0-RTT` без повторной выгрузки каталога (`SocketLink`, `SerialLink`, `AmpShmLink`).
  - Выбор политики `BestEffort` (`KEEP_LAST(1)`) или `Reliable` (`KEEP_ALL`, `ODX_LINK_RELIABLE`) на уровне каждого сигнала по модели `OMG DDS v1.4`, отправка по изменению (`Send-on-Delta` / `PETC`), ограничение частоты, адаптивное управление потоком, `odx_link_next_wait()` и компактные 3-байтовые единицы СИ (`unit_code` + `si_prefix`).
  - Однокадровая запись буферов (`ODX_MSG_BUF_SINGLE = 0x44`) и потоковая передача `BLOB` объёмом до `268 435 451 Б` со сквозным `CRC-32C` (`DEFERRED_CRC`), двухфазным выполнением команд `Select-Before-Operate` (`SBO`) и кэшем идемпотентности на `16` запросов.
- **Прикладной API C11 / C++20, `ODX_ENUM` и конфигурация сборки (`odx_link_opts.h`, `odx_enum.h`, `odx_user.h`):**
  - Лаконичные функции и макросы C11 (`ODX_LINK_STATIC`, `ODX_START_PIPE`, `ODX_START_DUAL`, `odx_param*`, `odx_stream*`, `odx_cmd`, `odx_buf`, `odx_blob`, `odx_push*`, `odx_set*`, `odx_get`, `odx_call`, `odx_send`, `odx_send_reader`, `odx_poll`, `odx_status_str`) с флагами `ODX_MODE_*` наряду со структурами расширенных настроек.
  - Единый header-only интерфейс C++20 (`param`, `stream`, `stream_rx`, `cmd`, `buf_bind`, `blob_bind_sink`, `push`, `log`, `poll`, `*_async`, синхронные вызовы хоста `set`/`get<T>`/`get_or<T>`/`call`/`send`/`send_reader`, `odx::Result<T>`, `odx::to_string`) для `Link`, `SocketLink`, `SerialLink`, `AmpShmLink`, `Rs422Node`, `Rs485Node`, `NetxDuoNode` и `Stm32f7*Node`.
  - Словари перечислений `ODX_ENUM(Type, ...)` во Flash без расхода RAM (`0xFE01..0xFEFF`) для C11 и C++20, поддержка всех 11 скалярных типов, проверка прав чтения/записи и границ `[min, max]`, а также переопределение лимитов через `-DODX_USER_FILE=...`.
- **Опциональные встраиваемые сервисные модули (`cmake/modules.cmake`, Cortex-M7 `-Os`, `0 Б` RAM, `0 Б` без линковки):**
  - `ordatrix::router` (`2 432 Б`): многопортовая маршрутизация по `dst_node_id` без копирования нагрузки.
  - `ordatrix::arq` (`4 476 Б`): скользящее окно `Selective-Repeat Micro-ARQ` (`W = 1..8`, кадры `AQ`, `SACK`).
  - `ordatrix::rs485` (`5 062 Б`): полудуплексный `RS-485` (управление `DE` до `TC`, подавление эха, пакетная отправка ответов, перехват стартового текстового лога) и полнодуплексный `RS-422` (разделение `OX` и `AQ`).
  - `ordatrix::scope` (`1 720 Б`): кольцевой осциллограф в ОЗУ с предзаписью до триггера (`XOSP`, `odx_scope_send` / `Scope::send`).
  - `ordatrix::persist` (`1 622 Б`): двухслотовое энергонезависимое хранилище параметров A/B (`OXNV`, `odx_persist_bind` / `Persist::bind`).
  - `ordatrix::ota` (`1 106 Б`): потоковый приёмник прошивок без собственного заголовка-обёртки (принимает образы MCUboot, сырые бинарники и прошивки ПЛИС напрямую) с проверкой размера до стирания, `CRC-32C`, опциональным `verify_image` и активацией по `SBO` (`odx_ota_bind` / `OtaReceiver::bind`).
- **Адаптеры платформ, инструменты и верификация (`adapters/*`, `tools/`):**
  - Адаптеры хоста и общей памяти: `ordatrix::socket` (`SocketLink`), `ordatrix::serial` (`SerialLink`), `ordatrix::amp_shm` (`1 436 Б` Cortex-M7 `-Os`, `0 Б` RAM, `AmpShmLink`), аппаратный CRC `ordatrix::crc_stm32` (`954 Б` / `4 Б` `.bss`) и `ordatrix::crc_arm_acle` (`176 Б`).
  - Адаптеры RTOS, сети и HAL МК: `ordatrix::threadx` (`1 257 Б`), `ordatrix::netxduo` (`2 870 Б`) и `ordatrix::stm32f7` (`1 604 Б`, `0 Б` RAM), а также примеры интеграции (`stm32h7_eth_zerocopy`, `stm32_rs485_pwm_sync`, `amp_linux_bridge`).
  - Диссектор Wireshark на Lua (`tools/wireshark_odx.lua`), пакеты CMake/CPack/`pkg-config`, документация Doxygen, `9` целей `libFuzzer`, `304` набора CTest (`dev`, `release -O3`, `asan-ubsan`, `45` многопоточных наборов `TSan`, `31` кросс-тест в `QEMU` ARM/AArch64), покрытие ядра LLVM **`99.35%` строк и `95.39%` ветвлений**, статический объём ядра `53 096 Б` Flash / `0 Б` RAM на Cortex-M7 `-Os`.
