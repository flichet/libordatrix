**Язык:** [English](README.md) | **Русский**

# Ordatrix (`libordatrix`) — Промышленный C11 / C++20 протокол телеметрии, RPC и «Чёрного канала»

> **Детерминированный бинарный протокол телеметрии, настройки и управления на C11 и C++20 без динамического выделения памяти (`0 malloc`) для bare-metal МК, RTOS и Linux/Windows — поверх UART, RS-485, UDP/TCP и Shared-SRAM.**

[![CI](https://github.com/flichet/libordatrix/actions/workflows/ci.yml/badge.svg)](https://github.com/flichet/libordatrix/actions/workflows/ci.yml)
[![Release v1.0.0](https://img.shields.io/badge/release-v1.0.0-blue.svg)](https://github.com/flichet/libordatrix/releases)
[![License Apache-2.0](https://img.shields.io/badge/license-Apache--2.0-green.svg)](https://www.apache.org/licenses/LICENSE-2.0)
[![Standards C11 / C++20](https://img.shields.io/badge/standards-C11%20%7C%20C%2B%2B20-informational.svg)](CMakeLists.txt)
[![Coverage](https://img.shields.io/badge/coverage-99.4%25%20lines%20%7C%2095.4%25%20branches-brightgreen.svg)](.github/workflows/ci.yml)
[![Heap](https://img.shields.io/badge/heap-0%20B%20%2F%20zero--malloc-success.svg)](docs/integration_guide.md)

**Ordatrix** объединяет потоковую телеметрию с низкой задержкой, встроенный самоописываемый каталог узла, математически проверенную целостность кадров на зашумлённых линиях («Чёрный канал») и двухфазное выполнение ответственных команд `Select-Before-Operate` (`SBO`) поверх любого потока байтов или дейтаграмм (`UART`, `RS-422/485`, `Shared SRAM`, `NetX Duo`, сокетов ОС или `pipe`). Ядро на C11 (`include/ordatrix/`, `src/`) и опциональные модули для микроконтроллеров работают без кучи (`0 malloc`), без изменяемых глобальных переменных и без заголовков ОС.

---

## 1. Архитектура и формат кадра

```mermaid
flowchart TB
    APP["Прикладной код: прошивка C11 или сервис C++20"]
    SYM["Уровень узла: odx_link_t / odx::Link (параметры, потоки, команды, логи, буферы, кэш каталога 0-RTT)"]
    CHAN["Канальные движки: odx_dgram (окно 64 пакета, фрагментация, TTL) и odx_session (Bip-Buffer, SBO, BLOB)"]
    WIRE["Формат кадра: 24 Б LE заголовок (hdr_crc8) + данные + опциональный 2 Б dst_node_id + 1/2/4 Б CRC"]
    HAL["Контракт транспорта (odx_io.h): odx_dgram_io_t, odx_pipe_io_t, опциональный хук аппаратного CRC"]
    ADAPT["Опциональные модули и адаптеры: Router | ARQ | RS-485 | Scope | Persist | OTA | Socket | Serial | AMP | RTOS/HAL"]

    APP --> SYM --> CHAN --> WIRE --> HAL --> ADAPT
```

```text
+----------------------------------------------------------------------------------+
| Заголовок (24 Б, Little-Endian):                                                 |
| magic(2) | proto_ver(1) | msg_type(1) | node_id(2) | schema_or_cmd(2) |          |
| boot_id(4) | seq_or_req_id(4) | tick_ms(4) | flags|payload_len(3) | hdr_crc8(1)  |
+----------------------------------------------------------------------------------+
| Полезная нагрузка (0 .. effective_max_payload Б; MTU настраивается: 64 .. 4096 Б)|
+----------------------------------------------------------------------------------+
| Опциональный dst_node_id (2 Б, Little-Endian, только для адресных кадров на шине)|
+----------------------------------------------------------------------------------+
| Концевой CRC (1, 2 или 4 Б): CRC-32C (по умолч.), CRC-8-Fast, CRC-16-K4, CRC-32-K6|
+----------------------------------------------------------------------------------+
```

- **Три режима работы канала:** двухканальный (`dgram + pipe` — быстрая телеметрия без блокировок плюс надёжный поток для команд и передачи буферов), лёгкий дейтаграммный режим (`dgram`-only) или работа в одном потоке байтов (`ODX_CHANNEL_UNIFIED` при `dgram_io == NULL`, когда телеметрия и команды мультиплексируются в один `UART` / `RS-485` / `pipe`).
- **Ресинхронизация потока без копирования:** парсер `odx_session_t` разбирает кадры прямо в кольцевом буфере приложения (`Bip-Buffer`, `>= 2 * max_frame_size` — `1.5 КиБ` суммарной RX+TX памяти при базовом MTU `512 Б`), вычисляя CRC на стыке кольца из двух сегментов. Контрольная сумма шапки `hdr_crc8` (`CRC-8K/3` в байте `23`) отсекает битые длины за `O(1)` со сдвигом поиска ровно на `+1 Б`.
- **Согласуемые профили CRC:** четыре полинома Купмана/Кастаньоли масштабируются от `1 Б` (`CRC-8-Fast` для общей памяти внутри платы) до полного расстояния Хэмминга `HD = 6` на кадрах `4096 Б` (`CRC-32-K6`), с запретом понижения профиля после рукопожатия.
- **Качество обслуживания (QoS) для каждого сигнала:** в соответствии с моделью `OMG DDS v1.4` потоки и события выбирают режим `BestEffort` (`KEEP_LAST(1)`, всегда свежее значение без задержки очереди) или `Reliable` (`KEEP_ALL`, гарантированная доставка через надёжный поток или подтверждаемую команду).

---

## 2. Сравнение с аналогами

| Возможность | **Ordatrix v1.0.0** | MAVLink v2 | Cyphal (UAVCAN) | Protobuf (`nanopb`) | Modbus RTU/TCP | Raw COBS + CRC |
| --- | :---: | :---: | :---: | :---: | :---: | :---: |
| **Защита шапки + выбор профиля CRC** | `hdr_crc8` + `HD=2..6` | X.25 CRC-16 + sig | CRC-32C (transfer) | Зависит от транспорта | CRC-16 (только RTU) | Вручную |
| **QoS на уровне сигнала (`BestEffort` / `Reliable`)** | Встроенная маршрутизация | Нет | Приоритет передачи | Нет | Только опрос | Нет |
| **Контроль перезагрузки (`boot_id != 0`) и повторов** | Встроен (`64` пакета) | Счётчик `8` бит | Transfer-ID `5` бит | Нет | Нет | Нет |
| **Двухфазные команды (`Prepare -> Commit` SBO)** | Встроены + кэш на `16` | Внешние | Внешние | Внешние | Вручную | Нет |
| **Живой каталог узла и кэширование `0-RTT`** | `micro-CBOR` + хеш схемы | Генератор из XML | Генератор из DSDL | Генератор из `.proto` | Таблица регистров | Нет |
| **Отклонение `NaN` и `±Inf`** | Обязательно (`isfinite`) | Опционально | Опционально | Нет | Н/П | Вручную |
| **Мультиплексирование в одном потоке + сдвиг `+1 Б`** | `Bip-Buffer` + Unified | Ресинхр. кадра | CAN/UDP/Serial | Нужен внешний фрейминг | Опрос ведущим | Только разделитель |
| **`0 Б` кучи и `0` заголовков ОС в ядре** | Строгое правило | Header-only C | Рантейм `libcanard` | Статика C | Зависит | Вручную |

### Надёжность и защита данных
- **Целостность кадров и последовательностей (`IEC 61508` / `IEC 61784-3`, модель «Чёрного канала»):** отдельная контрольная сумма шапки `hdr_crc8` защищает поле длины до чтения концевого CRC; ненулевой `boot_id`, 32-битные номера пакетов и запросов, окно защиты от повторов на `64` пакета, контроль устаревания `ttl_ms` и таймаут сборки кадра `rx_assembly_timeout_ms` защищают от искажений, дубликатов и зависших обрывков.
- **Валидация входных данных (`IEC 62443-4-2 SL 1`):** нерекурсивный декодер `micro-CBOR` с ограниченной глубиной, обязательный отсев `NaN`/`±Inf` через `isfinite()`, проверка прав записи и диапазонов `[min, max]` для параметров, а также мгновенный сброс взведённого `SBO` при несовпадении токена или истечении времени окна.

> [!IMPORTANT]
> **Оговорка о сертификации:** библиотека `libordatrix` спроектирована по архитектурным принципам `IEC 61508`, `IEC 61784-3` и `IEC 62443-4-2 SL 1`, однако **не проходила** независимую сертификацию в аккредитованном органе. Анализ рисков, квалификация и сертификация конечного изделия выполняются системным интегратором.

---

## 3. Быстрый старт

```cmake
include(FetchContent)
FetchContent_Declare(ordatrix GIT_REPOSITORY https://github.com/flichet/libordatrix.git GIT_TAG v1.0.0)
FetchContent_MakeAvailable(ordatrix)

target_link_libraries(my_app PRIVATE ordatrix::ordatrix) # ядро C11; либо ordatrix::cpp, ordatrix::socket_cpp, ...
```

Установленный пакет также подключается через `find_package(Ordatrix 1.0 REQUIRED)` или `pkg-config --cflags --libs ordatrix`.

### C11 (микроконтроллер без ОС)

```c
#include <stdint.h>
#include "ordatrix/ordatrix.h"

static int32_t uart_send(void *ctx, const uint8_t *data, uint16_t len);
static uint32_t sys_tick_ms(void *ctx);

static odx_status_t on_calibrate(void *ctx, int64_t arg) {
    (void)ctx; (void)arg;
    return ODX_OK;
}

int main(void) {
    const odx_pipe_io_t uart_io = {uart_send, sys_tick_ms, NULL};
    float kp = 1.5F;
    float temp_c = 25.0F;
    uint8_t cal_table[128] = {0};

    ODX_LINK_STATIC(node, 16, 256); /* до 16 записей в каталоге, кадр до 256 Б */
    if (ODX_START_PIPE(node, 1U, 0x1001U, &uart_io, NULL) != ODX_OK) { return 1; }

    odx_param_range(&node, &kp, "kp", 0.0F, 20.0F, ODX_MODE_SBO);
    odx_stream(&node, &temp_c, "temp_c", 10U, ODX_MODE_FAST);
    odx_cmd(&node, "calibrate", on_calibrate, NULL, ODX_MODE_SBO);
    odx_buf(&node, "cal_table", cal_table, sizeof(cal_table), ODX_MODE_READ_WRITE, NULL, NULL);

    for (;;) {
        odx_push(&node, "temp_c", temp_c);
        odx_poll(&node);
    }
}
```

### C++20 (хост и встраиваемые узлы)

Одни и те же методы `param`, `stream`, `cmd`, `buf_bind`, `blob_bind_sink`, `push` и `poll` работают поверх `odx::Link`, `odx::SocketLink`, `odx::SerialLink`, `odx::AmpShmLink`, `odx::Rs485Node`, `odx::Rs422Node`, `odx::NetxDuoNode` и `odx::Stm32f7Rs485Node`:

```cpp
#include <atomic>
#include <cstdio>
#include "ordatrix/odx_socket.hpp"

int main() {
    std::atomic<float> kp{1.5F};
    std::atomic<float> temp_c{25.0F};

    odx::SocketLink node(1U);
    node.param(kp, "kp", 0.0F, 20.0F, odx::Sbo);
    node.stream(temp_c, "temp_c", 10U);
    node.set_unit("temp_c", odx::Unit::Celsius);
    node.cmd("calibrate", [](int64_t) { return odx::Status::Ok; }, odx::Sbo);
    if (!odx::ok(node.listen_and_start("127.0.0.1", 0U))) { return 1; }

    odx::SocketLink host(2U);
    if (!odx::ok(host.connect_and_start("127.0.0.1", node.tcp_port()))) { return 1; }

    host.set("kp", 4.25F); // Двухфазный SBO (Prepare -> Commit) выполняется автоматически
    if (auto res = host.get<float>("kp")) {
        std::printf("kp = %.2f\n", static_cast<double>(res.value));
    }
    host.call("calibrate", 1);

    host.stop();
    node.stop();
    return 0;
}
```

Полные самопроверяющиеся примеры: [`examples/mcu_quickstart.c`](examples/mcu_quickstart.c), [`examples/serial_quickstart.cpp`](examples/serial_quickstart.cpp) и [`examples/pc_quickstart.cpp`](examples/pc_quickstart.cpp). Символьные перечисления `ODX_ENUM`, потоковая передача крупных `BLOB`, встраиваемые сервисные модули (`ota`, `persist`, `scope`) и конфигурация через `odx_user.h` подробно разобраны в [docs/integration_guide.md](docs/integration_guide.md).

---

## 4. Контракт транспорта (`odx_io.h`)

Ядро подключается к любому физическому каналу, системному времени и опциональному аппаратному блоку CRC через простые таблицы указателей на функции без зависимостей от ОС и HAL:

```c
typedef struct {
    int32_t  (*send_dgram)(void *io_ctx, const uint8_t *frame, uint16_t len);
    uint32_t (*get_tick_ms)(void *io_ctx);
    uint32_t (*crc)(odx_crc_profile_t profile, const void *data, size_t len); /* NULL = программный CRC */
} odx_dgram_io_t;

typedef struct {
    int32_t  (*send_bytes)(void *io_ctx, const uint8_t *data, uint16_t len); /* возвращает 0..len или < 0 */
    uint32_t (*get_tick_ms)(void *io_ctx);
    uint32_t (*crc)(odx_crc_profile_t profile, const void *data, size_t len); /* NULL = программный CRC */
} odx_pipe_io_t;
```

Если `send_bytes` принял не весь кадр (`0 .. len - 1`, когда буфер DMA UART или сокета заполнен), `odx_session_t` сохраняет остаток в `tx_buf` и автоматически досылает его при следующих вызовах `odx_poll` / `poll()`.

---

## 5. Модули, адаптеры и объём памяти

Статический размер ядра (`src/odx_*.c`, флаг `-Os`, тулчейн CI Ubuntu 24.04: `arm-none-eabi-gcc 13.2.1` и `gcc 13.3.0`; `0 Б` `.data` и `0 Б` `.bss`, лимит стека `-Wstack-usage=384 -Werror`). Полные таблицы `sizeof` всех структур приведены в [docs/integration_guide.md](docs/integration_guide.md):

| Профиль сборки ядра | `.text` (Б) | `.rodata` (Б) | Итого Flash (Б) | Итого RAM (Б) |
| --- | ---: | ---: | ---: | ---: |
| **Cortex-M7 (`-Os`, таблица CRC 64 Б)** | **`50 992`** | **`2 104`** | **`53 096`** | **`0`** |
| Cortex-M7 (`-Os`, таблица CRC 1 КиБ) | `51 038` | `3 128` | `54 166` | **`0`** |
| Cortex-M0+ (`-Os`, таблица CRC 64 Б) | `54 562` | `2 104` | `56 666` | **`0`** |
| Хост x86-64 (`-Os`, таблица CRC 64 Б) | `78 420` | `2 482` | `80 902` | **`0`** |

| Пакет | Таргет CMake | Опция CMake | Cortex-M7 `-Os` Flash / RAM | Назначение |
| --- | --- | --- | :---: | --- |
| [adapters/router/](adapters/router/) | `ordatrix::router{_cpp}` | `ODX_BUILD_ROUTER_MODULE` | `2 432 Б / 0 Б` | Многопортовая маршрутизация `dst_node_id` без копирования нагрузки |
| [adapters/arq/](adapters/arq/) | `ordatrix::arq{_cpp}` | `ODX_BUILD_ARQ_MODULE` | `4 476 Б / 0 Б` | Скользящее окно `Selective-Repeat Micro-ARQ` (`W = 1..8`, `SACK`) |
| [adapters/rs485/](adapters/rs485/) | `ordatrix::rs485{_cpp}` | `ODX_BUILD_RS485_MODULE` | `5 062 Б / 0 Б` | Полу- и полнодуплексный `RS-485` / `RS-422` (`DE`/`TC`) и перехват текстового лога |
| [adapters/scope/](adapters/scope/) | `ordatrix::scope{_cpp}` | `ODX_BUILD_SCOPE_MODULE` | `1 720 Б / 0 Б` | Кольцевой осциллограф в ОЗУ с предзаписью до триггера (`XOSP`) |
| [adapters/persist/](adapters/persist/) | `ordatrix::persist{_cpp}` | `ODX_BUILD_PERSIST_MODULE` | `1 622 Б / 0 Б` | Двухслотовое энергонезависимое хранилище параметров A/B (`OXNV`) |
| [adapters/ota/](adapters/ota/) | `ordatrix::ota{_cpp}` | `ODX_BUILD_OTA_MODULE` | `1 106 Б / 0 Б` | Потоковый приёмник прошивок без собственного заголовка с активацией по `SBO` |
| [adapters/threadx/](adapters/threadx/) | `ordatrix::threadx{_cpp}` | `ODX_BUILD_THREADX_ADAPTER` | `1 257 Б / 0 Б` | Eclipse ThreadX: источник времени, мьютекс `TX_INHERIT` и рабочий поток |
| [adapters/netxduo/](adapters/netxduo/) | `ordatrix::netxduo{_cpp}` | `ODX_BUILD_NETXDUO_ADAPTER` | `2 870 Б / 0 Б` | Двухканальный транспорт `UDP` + `TCP` для NetX Duo (`ZEROCOPY` / `BUFFERED`) |
| [adapters/stm32f7/](adapters/stm32f7/) | `ordatrix::stm32f7{_cpp}` | `ODX_BUILD_STM32F7_ADAPTER` | `1 604 Б / 0 Б` | Драйвер STM32F7 HAL UART (`DMA`/`IT`, `DE`/`DEM`, D-Cache и MPU) |
| [adapters/crc_stm32/](adapters/crc_stm32/) | `ordatrix::crc_stm32{_cpp}` | `ODX_BUILD_CRC_STM32_ADAPTER` | `954 Б / 4 Б` | Аппаратный блок STM32 CRCv2 (полиномы `8`/`16`/`32` бит) |
| [adapters/crc_arm_acle/](adapters/crc_arm_acle/) | `ordatrix::crc_arm_acle{_cpp}` | `ODX_BUILD_CRC_ARM_ACLE_ADAPTER` | `176 Б / 0 Б` | Аппаратные инструкции ARMv8 `__crc32c*` |
| [adapters/amp_shm/](adapters/amp_shm/) | `ordatrix::amp_shm{_cpp}` | `ODX_BUILD_AMP_SHM_ADAPTER` | `1 436 Б / 0 Б` | Неблокирующие SPSC-кольца в общей памяти + `AmpShmLink` (`0-RTT`) |
| [adapters/socket/](adapters/socket/) | `ordatrix::socket{_cpp}` | `ODX_BUILD_SOCKET_ADAPTER` | `Хост (POSIX / WinSock2)` | Многопоточный транспорт сокетов `UDP` + `TCP` (`SocketLink`) |
| [adapters/serial/](adapters/serial/) | `ordatrix::serial{_cpp}` | `ODX_BUILD_SERIAL_ADAPTER` | `Хост (TTY / COM / pipe)` | Последовательные порты COM/TTY и каналы `pipe` (`SerialLink`) |

---

## 6. Сборка, пресеты и структура репозитория

| Пресет CMake | Назначение | Команда |
| --- | --- | --- |
| `dev` | Debug + `-Werror` + `304` теста CTest + проверка `clean-room` | `cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure` |
| `release` | Оптимизация `-O3` + `304` теста + бенчмарк `bench_core` | `cmake --preset release && cmake --build --preset release -j && ctest --preset release --output-on-failure` |
| `asan-ubsan` | Санитайзеры памяти и неопределённого поведения Clang | `cmake --preset asan-ubsan && cmake --build --preset asan-ubsan -j && ctest --preset asan-ubsan` |
| `tsan` | Clang ThreadSanitizer (`45` многопоточных наборов) | `cmake --preset tsan && cmake --build --preset tsan -j && ctest --preset tsan` |
| `coverage` | Проверка покрытия ядра LLVM (`99.35%` строк / `95.39%` ветвей) | `cmake --preset coverage && cmake --build --preset coverage -j` |
| `fuzz` | Фаззинг Clang `libFuzzer` (`9` целей протокола и модулей) | `cmake --preset fuzz && cmake --build --preset fuzz -j && ctest --preset fuzz` |

```bash
# Воспроизводимый запуск CI в Docker (Linux LP64 + ARM Cortex-M7/M0+ + AArch64 QEMU) на Windows, macOS и Linux:
python3 scripts/ci_local.py          # быстрая проверка; флаг --full запускает все 14 стадий матрицы CI

# Кросс-сборка под bare-metal ARM Cortex-M7 и отчёт по статическому объёму памяти:
cmake -S . -B build-m7 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m7 -DCMAKE_BUILD_TYPE=MinSizeRel
python3 scripts/measure_footprint.py --check-zero-ram
```

```text
libordatrix/
├── include/ordatrix/       # Публичные заголовки C11 (ordatrix.h) и header-only фасад C++20 (ordatrix.hpp)
├── src/                    # Чистое ядро C11 (0 заголовков ОС, 0 malloc, 0 изменяемой статики)
├── adapters/               # Встраиваемые модули (router, arq, rs485, scope, persist, ota) и адаптеры платформ
├── cmake/                  # Модульные таргеты, тулчейны (arm-none-eabi, aarch64), упаковка и покрытие
├── docs/                   # wire_spec.md, integration_guide.md и road_map.md
├── examples/               # Примеры быстрого старта и интеграции (STM32H7 Ethernet, STM32 RS-485, шлюз AMP)
├── fuzz/ & benchmarks/     # 9 целей libFuzzer и микробенчмарк пропускной способности bench_core
├── scripts/                # check_clean_room.py, measure_footprint.py и контейнерный раннер ci_local.py
├── tests/                  # 304 набора тестов C11 (Unity) и C++20 (GoogleTest), инъекция сбоев и потоки
└── tools/wireshark_odx.lua # Диссектор Wireshark на Lua для кадров Ordatrix и всех 4 профилей CRC
```

---

## 7. Документация, цитирование и лицензия

- **Спецификации и руководства:** [Спецификация протокола (`v1.0.0`)](docs/wire_spec.md) · [Руководство по интеграции и памяти](docs/integration_guide.md) · [Архитектурная дорожная карта](docs/road_map.md) · [Диссектор Wireshark](tools/wireshark_odx.lua)
- **Примеры для платформ:** [STM32H7 Zero-Copy Ethernet](examples/platforms/stm32h7_eth_zerocopy/README.md) · [STM32 RS-485 DMA и синхронизация ШИМ](examples/platforms/stm32_rs485_pwm_sync/README.md) · [Шлюз Shared-SRAM AMP в Socket](examples/platforms/amp_linux_bridge/README.md)
- **Автор и мейнтейнер:** **Андрей Саблин / Andrey Sablin** ([`@flichet`](https://github.com/flichet)) — `flichet@gmail.com` · Данные для цитирования: [`CITATION.cff`](CITATION.cff)
- **Лицензия и правила:** Apache License 2.0 ([`LICENSE`](LICENSE), [`NOTICE`](NOTICE)) · [Правила разработки](CONTRIBUTING.ru.md) · [Безопасность](SECURITY.ru.md) · [История изменений](CHANGELOG.ru.md) · [Кодекс поведения](CODE_OF_CONDUCT.ru.md)
