# Проверка общего конвейера иконок

`IconImage` и `RemoteIconCache` используются ресурсными страницами и pack-моделями
Modrinth/CurseForge. Загрузка не передаёт сырые сетевые данные в QPixmap/UI:
сначала декодирование, нормализация RGBA 96×96, атомарная запись PNG и проверка
файла. Ключ диска — SHA-256 URL, заглушка рисуется без плагинов изображений.

## Запуск

Нужны зависимости основного проекта: Qt 6.8.3 Widgets/Test/Svg, libwebp и
libavif с dav1d из `vcpkg.json`. После конфигурации:

```cmd
cmd.exe /d /c Build-Fantasy.cmd
```

В среде с Qt `bin` в PATH и доступными Qt image/platform plugins:

```powershell
.\build-fantasy\LauncherTests.exe IconImage_test -o icon-unit.txt,txt
ctest --test-dir build-fantasy --output-on-failure
```

Локальный HTTP-сервер unit-тестов покрывает 429/5xx/сетевые повторы, redirect,
fallback, неверный MIME, отсутствие иконки, deduplication и предел параллелизма.
Форматы, первый кадр анимации, размеры, RGBA/padding, атомарная перезапись,
reuse и восстановление испорченного/устаревшего/legacy-кэша проверяются отдельно.

Для реальных публичных URL используйте **новый, ещё не существующий** каталог:

```powershell
$samples = Join-Path $env:TEMP ('fantasy-icon-samples-' + [guid]::NewGuid())
python .\tests\fantasy\icons\collect_samples.py $samples
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tests\fantasy\icons\Run-FantasyIconSmoke.ps1 -Samples (Join-Path $samples 'samples.json')
```

Сборщик сохраняет статус, Content-Type, source/final URL, head32 и SHA-256
отдельных публичных ответов. Smoke заново загружает иконки через настоящий общий
кэш и проверяет DecorationRole четырёх моделей и suggested-instance callbacks.
Сравнение UI с PNG выполняется в premultiplied-alpha формате QPixmap, без
ложных расхождений от обратного округления RGB при частичной прозрачности.

Runner создаёт помеченную одноразовую папку с явным `--dir`. Пользовательские
аккаунты, настройки и экземпляры не используются. `report.json`, `process.log`
и PNG остаются в `fantasy-icon-tests/run-*`; не добавляйте эти данные в Git.
Отсутствующие публичные образцы/сетевые ошибки не считаются успешной проверкой.

## Зафиксированный результат 10.12.2026

- Полная чистая пересборка исходного дерева: 487/487 шагов.
- CTest: 24/24; IconImage: 24/24.
- Smoke: 88/88. Modrinth: 10 модов + 10 модпаков. CurseForge: 10 публичных
  проектов через ресурсную и pack-модели; всего 30 образцов / 40 model records.
- В сетевых журналах: 15 WebP, 23 PNG, 2 JPEG; все 40 запросов завершились HTTP
  200 и успешным декодированием. Два WebP имели Content-Type `image/png`.
- Независимая проверка диска: 40 PNG 96×96, RGBA8, корректные CRC и scanlines,
  имена совпадают с SHA-256 URL. Suggested-icon callbacks: 2/2.
- Два PNG имели разные head32 в отдельных запросах сборщика и Qt-клиента:
  побайтовое равенство разных CDN-ответов не предполагается. Каждый ответ и
  нормализованный файл проверялись независимо.

CurseForge-метаданные взяты из публичного widget API без ключей. Проверены
потребители иконок, **не** авторизованный поиск/скачивание CurseForge.
Результат выборки не доказывает работоспособность всех проектов или игр.

Настоящий Fantasy Application/MainWindow дал 24/25: проверка прозрачности
углов остаётся неуспешной. Minecraft не запускался. Portable текущего патча,
runtime deployment и повторная распаковка не проверены. Релиз `v1.0.0` и его
архивы этой проверкой не обновлялись. Авторизация и лицензии не изменялись.
