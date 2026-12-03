# Syntropic System Monitor

Syntropic System Monitor (SSM) is a Windows desktop utility for viewing live resource use, recording diagnostic sessions, and reviewing performance history. The interface is English; this README is Russian.

## Возможности

- Сводка и графики CPU, памяти, GPU, дисков и сетевых интерфейсов.
- Таблица процессов и дерево по PID/PPID с поиском, сортировкой и подробностями.
- История загрузки и событий диагностики в SQLite.
- Правила для продолжительной высокой нагрузки CPU, давления памяти, высокой загрузки диска, ресурсоёмких процессов и возможного роста private bytes.
- Повторный анализ сохранённой сессии и экспорт JSON, CSV или HTML.
- Настраиваемый интервал 500–5000 мс, ограничение базы и срок хранения; темы Light и Dark.

SSM работает в пользовательском режиме и не требует сети или прав администратора. Для отдельных системных процессов Windows может ограничивать доступ; такие показатели остаются `N/A`. Правила диагностики показывают совпавшие признаки и рекомендации, а не доказанную причину сбоя. Детали реализации и ограничения перечислены в [описании архитектуры](docs/architecture.md).

## Сборка

Поддерживается Windows 10/11 x64, C++20, Qt 6 Widgets/Core/Sql, MinGW-w64 и CMake с Ninja. Для разработки использован Qt 6.10.2 и MinGW 13.1.

```powershell
$env:PATH = "C:\Qt\Tools\mingw1310_64\bin;C:\Qt\6.10.2\mingw_64\bin;$env:PATH"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH=C:\Qt\6.10.2\mingw_64
cmake --build build --target ssm ssm_tests ssm_benchmark
ctest --test-dir build --output-on-failure
```

Если MinGW или Qt установлены в другом месте, укажите соответствующие каталоги. SQLite поставляется через Qt-драйвер `QSQLITE`; отдельный сервер базы данных не нужен.

## Запуск и упаковка

Запустите `build\ssm.exe`. База и настройки сохраняются в каталоге данных пользователя Windows. Чтобы подготовить переносимую папку Release x64 с Qt DLL, плагином SQLite и runtime MinGW, выполните:

```powershell
.\scripts\package-release.ps1
```

Скрипт принимает `-QtRoot`, `-MinGWRoot` и `-OutputPath`. Выходная папка по умолчанию — `dist\ssm-0.1.0-win64`; уже существующую папку скрипт не удаляет и не перезаписывает.

## Проверка производительности

`ssm_benchmark.exe` запускает настоящий интерфейс и движок мониторинга, затем измеряет CPU процесса относительно всех логических процессоров и working set. Пример:

```powershell
build\ssm_benchmark.exe --duration 60 --output benchmark.json
```

Фактические результаты, условия измерения и ограничения указаны в [docs/benchmark.md](docs/benchmark.md). Их следует переснять на целевой машине; значения не являются универсальной гарантией.

## Лицензия

GPL-3.0-only. Полный текст находится в [LICENSE](LICENSE).
