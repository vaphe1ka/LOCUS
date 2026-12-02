# LOCUS — комплексная приёмка перед первым релизом

Это процедура приёмки, а не новый roadmap. Объём: офлайн-продукт и W7–W12
из [ROADMAP](ROADMAP.md). W13–W16 (социальные функции, мультиплеер и
отдельный веб-портал) не являются условиями первого релиза.

## 0. Зафиксировать кандидата

- Выбрать один полный SHA main. Не смешивать разные сборки клиента,
  worker и сервера; при исправлении повторять затронутые проверки на новом SHA.
- Для этого SHA нужны успешные portable core, Windows и private backend CI,
  включая упаковку Linux backend и Windows ZIP. Отменённый или ещё идущий
  запуск не является PASS. Использовать workflow_dispatch при необходимости
  независимого прогона, не отменяемого следующими push.
- Зафиксировать серверную схему из build-info (на момент написания — 37),
  worker/media/provider image IDs, версию клиента, judgement V1,
  Difficulty V7, PP V4, replay LOCREP04, Ranking V1.
- Проверить manifest/SHA-256 обоих кандидатов согласно
  [release procedure](https://github.com/vaphe1ka/LOCUS-Online/blob/main/infra/release/README.md). Не исполнять непроверенный ZIP.
- Выделить тестовые карты, аккаунты A/B/C и отдельного администратора/
  модератора/reviewer. Не использовать единственную копию пользовательских
  данных, публичные аккаунты, музыку без разрешения или production-базу для
  отказов. Первый прогон — в закрытом окружении.

Результаты указывать PASS / FAIL / NOT RUN, с SHA и доказательством.
Наличие реализованной функции или теста не означает, что приёмка пройдена.

## A. Офлайн и реальная Windows

Выполнить A–E из [WINDOWS_ACCEPTANCE](WINDOWS_ACCEPTANCE.md), включая
полный кадр, звук/ввод, Unicode/DPI, launcher, clean-machine ZIP.

Дополнительно на актуальной сборке:
- HOME: случайная песня/фон, возврат из PLAY, корректная остановка при
  EDIT/SETTINGS/SKINS; отсутствие двойного воспроизведения.
- PLAY: NM, HT/DT, NC/DC, все допустимые моды, pause/seek/retry, последние
  ноты, музыкальные паузы и диагональные пересечения. Проверить одинаковую
  скорость выхода/входа персонажа, отсутствие лишней линии, совпадение
  подсказок и фактического маршрута. Тестировать несколько масштабов.
- EDIT: самостоятельный импорт OSU/OSZ создаёт пустой черновик с исходным
  аудио, оффсетом, BPM и временем предпросмотра.
- LOCUS-Converter: открыть OSZ, выбрать несколько сложностей, проверить
  паттерны в предпросмотре с музыкой и перемоткой, экспортировать LOCUS Pack.
  Импортировать этот пакет в игру, запустить карту и открыть её в редакторе.
- SKINS: live autoplay выбранной карты, seek/pause/resume, смена карты,
  возврат в обычную игру; preview не создаёт result/replay/online attempt,
  не меняет PLAY transport и не блокирует ввод.
- RESULTS: совпадение событий/оценок с сохранённым replay; история и
  профиль локальные, без автоматической отправки результатов.
- Производительность: замеры timing contract и runtime performance
  на заявленном устройстве; не заменять измерения визуальной оценкой.

## B. W7 — основной игровой онлайн

Запустить закрытый Windows/WSL stand по [инструкции](https://github.com/vaphe1ka/LOCUS-Online/blob/main/infra/dev/README.md).
Проверить readiness, schema, два независимых входа и сохранение данных
после штатного stop/start. Действия делать через игру, не SQL.

| ID | Проверка | Ожидается |
| --- | --- | --- |
| W7.1 | A публикует сохранённый set, B находит, скачивает и играет NM/HT75/DT125/RD | Один set, валидный серверный score, точные моды и rate, независимые аккаунты |
| W7.2 | Разрыв во время upload и validation, restart, переключение A/B, pause/resume | Тот же UUID/архив, нет дублей, чужая очередь не видна |
| W7.3 | Metadata/artwork update, затем изменение gameplay/audio, добавление/удаление/rename сложности, stale/foreign update | Та же competition для metadata; новая unranked для gameplay; конфликт stale; история неизменна |
| W7.4 | Withdraw, direct-ID access, попытка/публикация в полёте, restore и moderator hold | Нет новых скачиваний/attempt/PP; корректное завершение старых задач; restore не возвращает Rank сам; hold не снимает owner |
| W7.5 | Разрыв до/после issuance, quit, offline retry, restart с сохранённым replay | Exact retry/abandon; quota освобождается; нет потерянного принятого или двойного score |

## C. W8 — библиотека

| ID | Проверка | Ожидается |
| --- | --- | --- |
| W8.1 | Поиск Unicode, tags/mapper, сортировка, фильтры, несколько страниц и быстрое изменение запроса | Стабильная пагинация, нет устаревших ответов и withdrawn set |
| W8.2 | Download multi-difficulty pack, повреждённый/прерванный поток, отмена, restart, ограниченный тестовый том | Проверка digest/size, атомарная установка, предыдущие локальные карты целы |
| W8.3 | PLAY из установленной карты, online/offline, обновление и локальные edits | Правильная frozen revision, явный scoring mode, offline доступен, edits/history не перезаписываются |

## D. W9 — соревнование

| ID | Проверка | Ожидается |
| --- | --- | --- |
| W9.1 | Два игрока, несколько модов, равные scores, Unranked/Loved/Ranked, отзыв результата | Один best на player/category, правильный tie-break, Unranked/Loved не дают PP |
| W9.2 | Best/lower score, metadata vs gameplay update, revoke/ban/unrank, rebuild | Профиль, board и Ranking согласованы; incremental == full; нет старого PP |
| W9.3 | B смотрит score/replay A и историческую revision, corrupt/held/unsupported replay | Проверка immutable descriptor, точное воспроизведение, нет новых attempts, запрещённые bytes недоступны |
| W9.4 | Корпус реальных попыток, matched-density patterns и rates; прерванный recalc и повторный activate/rollback | Согласованные версии, desktop/worker parity; сравнение формул и обоснованная калибровка; нет mixed generations |

Для W9.4 использовать [competition policy](https://github.com/vaphe1ka/LOCUS-Online/blob/main/docs/ONLINE_COMPETITION_POLICY.md),
[difficulty](CHART_DIFFICULTY.md), [PP](PERFORMANCE.md). Сохранять
коммит, chart digest, rate/mod/seed, реальные grades/accuracy, stars/PP,
ощущение сложности и причину выброса. Не менять формулу только ради
подгонки к одной карте. Количественные критерии и решение по ранжированию
фиксировать отдельно; математическая верификация не доказывает отсутствие читов.

## E. W10 — модерация

| ID | Проверка | Ожидается |
| --- | --- | --- |
| W10.1 | Wrong owner/role, отзыв capability при запросе, просмотр audit | Сервер запрещает доступ; actor/action/reason/version сохраняются атомарно |
| W10.2 | Pending/Qualified/Ranked/Loved, запрещённые переходы, self-review, hold/release, gameplay update | Только разрешённые переходы; корректные catalog/board/PP и direct-ID ограничения |
| W10.3 | Жалоба на карту/игрока/score, evidence, решение, appeal, replay reuse, отзыв и возврат score | Отдельный audit; нет скрытого изменения PP по одному report; отзыв учитывается |
| W10.4 | Приглашённый C входит, moderator suspend/reinstate, старый токен и queued job | Нет SQL для штатной модерации; доступ и PP прекращаются; старый epoch не оживает; capability не восстанавливается |

## F. W11 — эксплуатация на отдельном Linux-хосте

Использовать production-профиль из [release procedure](https://github.com/vaphe1ka/LOCUS-Online/blob/main/infra/release/README.md),
а не публично выставленный dev stand.

| ID | Проверка | Ожидается |
| --- | --- | --- |
| W11.1 | SIGTERM/kill API, broker, scheduler, worker в upload/decode/verify/commit; restart | Корректный drain/recovery, нет двойного claim/score, нет чужих контейнеров, lease не воруется |
| W11.2 | Dedup, pending/quarantine, grace period, полный отдельный том, dry-run/sweep | Реальные byte quotas, не удалены живые ссылки/разрешённые исторические replays |
| W11.3 | Новая установка, отдельные UID/DB, rootless daemon, backup game/provider/objects, restore на чистом хосте | Сохранены subject/key IDs, вход и два аккаунта, digest, score/leaderboard; измерены RPO/RTO |
| W11.4 | 10 concurrent API users, 10k sets/100k scores; очередь, диск, память, fault alerts | p95 reads ≤250 ms без передачи/auth; p95 verify ≤10 s без backlog/transfer на заявленных short charts; доставка alert и recovery |
| W11.5 | Hostile pack/media/replay, limits, rate/quota races, DB grant leaks, API UID/socket denial, logs, TLS routes | Нет известной high-severity проблемы, ограничены ресурсы, нет секретов/чужих данных, rootless не откатывается в rootful |

Записать hardware, filesystem/mount options, CPU/RAM, runner, sample size,
dataset seed, p50/p95/p99, queue wait отдельно от исполнения,
worker timeout и RSS. Не считать CI runner измерением целевого хоста.
Проверить alerts фактическим получением уведомления, а не только promtool.
Не создавать искусственный full disk на системном томе.

## G. W12 — управляемая beta

| ID | Проверка | Ожидается |
| --- | --- | --- |
| W12.1 | Production realm, приглашение, настоящий SMTP/verify email/reset password, session revoke, disabled, privacy requests | Recovery без переиздания subject; refresh revoke; JWT максимум 120s + 30s skew; native и private support доступны |
| W12.2 | Rights declaration, жалоба/hold/direct-ID denial/PP correction, appeal; export, approved retirement и частный ответ | Оператор действительно обрабатывает запрос, утверждённые правила и контакты существуют; нет автоматической ложной отметки erasure |
| W12.3 | Реальный domain, HTTPS, firewall, отдельные origin, rootless, read-only gate, canary/rollback, external two accounts | preflight с внешней сети, нет открытых admin/DB/worker ports; восстановление сохраняет данные |
| W12.4 | Verified portable ZIP на чистой Windows, version/origin, notices, support, limited beta | Записаны SHA и known limitations; monitoring/support работают; owner принимает отдельное решение о публикации |

### Решения владельца до публичного открытия

Оператор, юрисдикция, домены, хост/ресурсы и поддерживаемая версия ОС;
верифицированный адрес поддержки, privacy и жалоб/appeals; реальные
SMTP и канал alerts; условия использования и privacy notice;
сроки хранения raw replays, исторического контента, audit и backup;
основания для hold/удаления и политика повторных нарушителей.
Юридическое согласование и реальные контакты нельзя заменить
автоматическими тестами. До их утверждения регистрация/публикация закрыты.
Использовать [операторскую процедуру](https://github.com/vaphe1ka/LOCUS-Online/blob/main/infra/release/README.md) для
export/retire/resolve; не выдавать сохранённые доказательства третьим лицам.

## Отчёт и решение

```text
Candidate full SHA:
Core CI / Windows CI / backend CI (URLs + PASS/FAIL):
Client version/origins / server schema:
Worker / media / identity image IDs:
Windows hardware/OS/DPI/audio/input:
Linux host/storage/CPU/RAM:
A:
B W7.1–W7.5:
C W8.1–W8.3:
D W9.1–W9.4:
E W10.1–W10.4:
F W11.1–W11.5:
G W12.1–W12.4:
Measurements/artifacts:
Known issues and reproduction:
Backup restore RPO/RTO:
Operator/legal/support approval:
Decision: private candidate / limited beta / blocked
```

Закрывать checkbox в ROADMAP только с доказательством по его критериям.
При найденной программной регрессии исправить её и перепроверить
затронутые пункты. Не открывать public registration/upload и не
создавать публичный релиз без явного решения владельца.
