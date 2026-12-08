**Язык:** [English](CONTRIBUTING.md) | **Русский**

# Правила разработки и приёмки изменений (`libordatrix`)

Документ задаёт правила проектирования, кодирования, проверки и оформления коммитов / Pull Request в `libordatrix`. Спецификация бинарного протокола приведена в [`docs/wire_spec.md`](docs/wire_spec.md). Отправляя изменения, вы соглашаетесь с [`CODE_OF_CONDUCT.ru.md`](CODE_OF_CONDUCT.ru.md) и передаёте код на условиях лицензии `Apache-2.0`. Об уязвимостях в парсерах и конечных автоматах сообщайте приватно согласно [`SECURITY.ru.md`](SECURITY.ru.md), не публикуя их в открытых Issue или PR.

---

## 1. Обоснованность технических решений

В коде, заголовках и документации не допускаются произвольные «магические константы», догадки и неподтверждённые заявления об аппаратуре или скорости работы. Каждый численный лимит, алгоритм, порог или таймаут должен опираться минимум на один проверяемый источник:

1. **Разрядность типа данных или поля кадра** с явной защитой от переполнения на границах.
2. **Математический расчёт** без скрытой потери заявленных свойств на всём рабочем диапазоне.
3. **Опубликованный отраслевой или протокольный стандарт.**
4. **Воспроизводимый замер или документация производителя микросхемы** (`scripts/measure_footprint.py`, `benchmarks/` или Reference Manual с разделением физических ограничений интерфейса и накладных расходов ПО).

---

## 2. Изоляция слоёв и гигиена репозитория

1. **Независимость от внешних проектов:** в коде, тестах, документации, CMake, скриптах, именах веток и сообщениях коммитов запрещены упоминания внешних или зависимых проектов, заказчиков, закрытых изделий, внутренней инфраструктуры, приватных доменов/IP, локальных путей машины и ключей доступа.
2. **Изоляция ядра:** в `include/ordatrix/` и `src/` не должно быть **ни одного упоминания** семейств МК/CPU, ОС/RTOS, сетевых стеков, транспортных протоколов и платформенных заголовков (`<windows.h>`, `<sys/socket.h>`, `<unistd.h>`, `<pthread.h>`, `<arm_acle.h>`, CMSIS). Изолированные тесты ядра, `fuzz/`, `benchmarks/` и `docs/wire_spec.md` также не привязываются к сетевым транспортам. Весь ввод-вывод инвертирован через `include/ordatrix/odx_io.h`.
3. **Граница адаптеров и отсутствие внешних зависимостей:** вызовы ОС, интринсики процессора, барьеры памяти и регистры периферии размещаются только в опциональных пакетах `adapters/*` (`cmake/adapters.cmake`, `cmake/modules.cmake`) и примерах для платформ `examples/platforms/*`. Ядро и адаптеры не используют сторонних runtime-зависимостей (тестовые фреймворки подключаются только при `ODX_BUILD_TESTS=ON`).
4. **Именование и чистота дерева:** функции и типы C используют префикс `odx_` / `ODX_`, C++ — пространство имён `namespace odx`, CMake-таргеты — `ordatrix::*`. Называйте файлы, таргеты, тесты и символы по имени подсистемы или поведения протокола — не используйте в именах номера этапов дорожной карты, версий релиза или порций исправлений. Каталоги сборки и профилирования (`build*`, `*.profraw`, `*.profdata`, `test-results/`) не должны попадать в Git; внешние ссылки проверяются по списку `scripts/check_clean_room.py`.

---

## 3. Стандарты кода, памяти, ABI и версионирования

- **Язык, форматирование и документация API:** ядро написано на C11 (`-std=c11`), фасад — на C++20 (`include/ordatrix/ordatrix.hpp`, header-only). Код собирается без предупреждений с `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` (`/W4 /WX` на MSVC), форматируется по `.clang-format` (`SortIncludes: Never` сохраняет порядок платформенных заголовков в адаптерах) и проходит `doxygen Doxyfile` без предупреждений.
- **Память и стек:** в ядре и встраиваемых модулях запрещены `malloc` / `calloc` / `realloc` / `free`, `alloca` / VLA и изменяемые глобальные или `static` переменные. Буферы передаются вызывающей стороной; не встраивайте буферы максимального MTU внутрь структур состояния и не размещайте буферы кадров на стеке (проверяется флагом `-Wstack-usage=384 -Werror` на всех встраиваемых C11-целях под GCC).
- **Бинарная сериализация и конечные автоматы:** используйте целочисленные типы фиксированной ширины (`<stdint.h>`), побайтовую запись или `memcpy` без невыровненного приведения указателей, а также проверки `_Static_assert` / `static_assert`. Любая асинхронная операция и сборка потокового кадра обязаны иметь конечный таймаут и чистый сброс при обрыве связи.
- **SemVer 2.0.0 и синхронизация версии:** в пределах линейки `1.x` сохраняется бинарная совместимость кадра `proto_ver = 1` и обратная совместимость публичного API; несовместимые изменения предварительно обсуждаются в GitHub Issue. Номер версии синхронно обновляется:
  - в файлах сборки и метаданных: `CMakeLists.txt`, `include/ordatrix/odx_version.h`, `Doxyfile`, `CITATION.cff`, `sonar-project.properties`, `tools/wireshark_odx.lua`, `.github/ISSUE_TEMPLATE/bug_report.yml`;
  - в документации: `CHANGELOG*.md`, `README*.md`, `SECURITY*.md`, `docs/integration_guide.md` и `llms.txt`.
- **Размер файлов и заголовки SPDX:** каждый файл репозитория должен содержать **не более `500` строк** и переводы строк **`LF` (`\n`)**. Первая строка всех исходников и заголовков C/C++, линкер-скриптов, `CMakeLists.txt`, `Doxyfile`, `.cmake`, `.lua`, `.py`, `.in`, `.devcontainer/Dockerfile` и YAML-конфигураций должна содержать `SPDX-License-Identifier: Apache-2.0`.

---

## 4. Синхронность документации и покрытие тестами

- **Комплексность изменений:** правки формата кадра, публичного API или размеров структур сопровождаются обновлением `docs/wire_spec.md`, таблиц памяти в `docs/integration_guide.md` (`scripts/measure_footprint.py`), двуязычных `README*.md`, диссектора `tools/wireshark_odx.lua`, фаззеров и модульных тестов.
- **Порог покрытия:** ядро (`src/` + `include/ordatrix/`) должно удерживать покрытие **`>= 98.0%` по строкам** и **`>= 95.0%` по ветвлениям**, включая негативные тесты на битые заголовки и CRC, нехватку буферов, отмену операций и таймауты.

---

## 5. Порядок коммитов и проверки

Один коммит решает одну логическую задачу. Сообщения коммитов пишутся на английском языке по правилам **Conventional Commits** (`feat(core): ...`, `fix(serial): ...`, `docs: ...`, `test(fuzz): ...`).

### Уровень А — Обязательный локальный минимум перед коммитом (любая ОС)

```bash
# 1. Проверка чистой комнаты, SPDX, лимита 500 строк, LF и синхронности версий
python3 scripts/check_clean_room.py   # Windows: python scripts/check_clean_room.py

# 2а. Сборка с -Werror и прогон всех тестов (Linux / macOS / Windows с Ninja)
cmake --preset dev && cmake --build --preset dev -j && ctest --preset dev --output-on-failure

# 2б. Альтернатива для Visual Studio на Windows (без Ninja)
cmake -S . -B build-msvc -DODX_WARNINGS_AS_ERRORS=ON && cmake --build build-msvc --config Debug --parallel && ctest --test-dir build-msvc -C Debug --output-on-failure
```

Перед `git commit` убедитесь, что `git status` чист (каталоги `build*` не отслеживаются), и просмотрите `git diff --cached`.

### Уровень Б — Полная матрица CI (Linux / WSL / Docker)

Для запуска полного окружения Ubuntu 24.04 (`LP64` + `ARM` + `AArch64`) одной командой с Windows, macOS или Linux через Docker (или внутри `.devcontainer/`) используйте `python3 scripts/ci_local.py` (`python scripts/ci_local.py` на Windows; флаг `--full` прогоняет все 14 стадий матрицы CI):

```bash
# Сборка Release (-O3) и санитайзеры памяти, UB и потоков (Clang)
cmake --preset release && cmake --build --preset release -j && ctest --preset release --output-on-failure
cmake --preset asan-ubsan && cmake --build --preset asan-ubsan -j && ctest --preset asan-ubsan --output-on-failure
cmake --preset tsan && cmake --build --preset tsan -j && ctest --preset tsan --output-on-failure

# Покрытие ядра, кросс-сборка Cortex-M7 / Cortex-M0+, Doxygen, проверка Lua и замер памяти
cmake --preset coverage && cmake --build --preset coverage -j
cmake -S . -B build-m7 -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m7 -DODX_WARNINGS_AS_ERRORS=ON && cmake --build build-m7 -j
cmake -S . -B build-m0p -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-none-eabi.cmake -DODX_ARM_CPU=cortex-m0plus -DODX_WARNINGS_AS_ERRORS=ON && cmake --build build-m0p -j
doxygen Doxyfile && luac5.4 -p tools/wireshark_odx.lua && python3 scripts/measure_footprint.py --check-zero-ram
```
