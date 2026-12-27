# Материалы для отчёта и защиты проекта

**Дисциплина:** Программирование (РТУ МИРЭА, ИТУ, каф. ИТГУ)  
**Студент:** Ефимов Максим Юрьевич, гр. УИБО-11-25  
**Руководитель:** Марухленко А.Л.  
**Тема индивидуального модуля:** «Алгоритм поиска экстремальных значений в числовых массивах»  
**Базовый проект:** REST-API сервер на C++17 с RBAC и SQLite (`https://github.com/mal-corp/rest-c`)

---

## 1. Аудит исходного сервера `mal-corp/rest-c` (раздел 1.8 отчёта)

При исследовании исходного кода сервера и проверке эндпоинтов на соответствие ТЗ (`src/modules/individual/README.md`) выявлено **10 несоответствий** (включая намеренно заложенные ошибки RBAC). Все дефекты исправлены и проверены автотестами.

| № | Файл и эндпоинт / функция | Что было в исходном сервере | Требование ТЗ / проблема | Что исправлено |
|---|---|---|---|---|
| 1 | `src/routes/auth.hpp` — `GET /api/v1.1/auth/users` | Проверка `!auth(...) \|\| !admin(role)` возвращала `403` без токена | п. 3.5 ТЗ: отсутствие или истечение токена должно возвращать `401`, нехватка роли — `403` | Разделены проверки: `!auth(...)` -> `401 Unauthorized`, `!admin(role)` -> `403 Forbidden` |
| 2 | `src/routes/auth.hpp` — `DELETE /api/v1.1/auth/users` | Проверка `!auth(...) \|\| !admin(role)` возвращала `403` без токена; `admin` мог удалить другого `admin`; удаление `owner1` возвращало `400`; сессии удалённого пользователя не очищались | п. 3.4, 3.5 ТЗ: `admin` удаляет только пользователей с ролью `user`; `owner1` удалять нельзя; без токена — `401` | Разделены `401`/`403`; `target == "owner1"` -> `403`; запрещено удаление `admin`/`owner` от имени `admin` (`403`); добавлена очистка `DELETE FROM sessions WHERE user_id=?` |
| 3 | `src/routes/auth.hpp` — `PUT /api/v1.1/auth/users/password` | `admin` мог сменить пароль `owner1` и другому `admin`; не проверялось существование `target` (возвращалось `200` вместо `404`) | п. 3.4, 3.5 ТЗ: `admin` меняет пароль только себе и группе `user`, `owner` — всем; несуществующий пользователь -> `404` | Добавлена выборка `SELECT id,role FROM users WHERE username=?`; при отсутствии -> `404`; если `role == "admin"` и `target != name` и `target_role != "user"` -> `403` |
| 4 | `src/routes/public.hpp` — `GET /api/v1.1/admin/stats` | Проверка `!Auth::auth(...) \|\| !Auth::admin(role)` возвращала `403` без токена | п. 3.5 ТЗ: без токена -> `401`, с ролью `user` -> `403` | Разделены проверки `401 Unauthorized` и `403 Forbidden` |
| 5 | `main.cpp` — `svr.set_error_handler(...)` | Обработчик ошибок всегда перезаписывал `res.body` на `{"status":...,"error":"Request failed",...}` для любых статусов `>= 400` | п. 4.3 ТЗ: при ошибке валидации тело ответа должно быть `{"error": "<описание>"}` (подробный текст ошибки затирался) | Добавлена проверка `if (!res.body.empty()) return;` — сохраняются конкретные сообщения ошибок валидации и RBAC |
| 6 | `src/database.hpp` — `write_log(...)` | Выполнялся `INSERT INTO logs (status,message) VALUES (?,?)` без колонки `datetime` | Логи должны содержать отметку времени `YYYY-MM-DD HH:MM:SS` | Исправлен запрос: `INSERT INTO logs (datetime,status,message) VALUES (?,?,?)` с `now_iso()` |
| 7 | `src/routes/auth.hpp` — `POST /api/v1.1/auth/register` | При создании нового пользователя возвращался статус `200 OK` | п. 3.5 ТЗ и REST-конвенция: создание ресурса -> `201 Created` | Установлен `res.status = 201` при успешной регистрации |
| 8 | `src/routes/public.hpp` — `GET /api/v1.1/counters` | `successful_calculations` считал все строки `works` без фильтрации | Ошибочные записи в `works` не должны засчитываться как успешные расчёты | Фильтр `WHERE result_json NOT LIKE '%"error"%'` для успешных и `LIKE '%"error"%'` для ошибок |
| 9 | `src/routes/auth.hpp` — `GET /api/v1.1/auth/profile` | В `std::tm tm_buf{}` не задавалось `tm_buf.tm_isdst = -1` перед `mktime` | При переходе на летнее время `ttl_seconds_left` мог смещаться на 3600 с | Добавлено `tm_buf.tm_isdst = -1;` |
| 10 | `src/crypto.hpp` — `make_token()` | `static std::mt19937_64 rng` использовался из пула потоков `httplib` без синхронизации | Состояние гонки (data race) при параллельных входах | Генератор защищён мьютексом `static std::mutex rng_lock` |

Дополнительно в `frontend/index.html` пресет `"calc-ind"` обновлён под входной JSON модуля поиска экстремумов (`{"data": [12, -7, 45, 3.5, 45], "desired_range": 20}`).

---

## 2. Постановка задачи, формулы и алгоритмы (глава 2 отчёта)

### 2.1. Постановка задачи

На вход эндпоинта `POST /api/v1.1/works/calc-individual` (требуется Bearer-токен) подаётся JSON-объект:

```json
{
  "data": [12, -7, 45, 3.5, 45],
  "desired_range": 20
}
```

**Ограничения входных данных:**
- `data` — обязательное поле, одномерный массив вещественных чисел (`double`), размер `1 <= n <= 100` (`MAX_SIZE = 100`), все элементы — конечные числа;
- `desired_range` — обязательное поле, вещественное число `D >= 0`.

**Расчётные формулы:**
1. Максимальный элемент массива (при повторении фиксируется номер первого вхождения `max_index` в нумерации `1..n`):
   $$M = \max\{x_1, x_2, \dots, x_n\}$$
2. Минимальный элемент массива (номер первого вхождения `min_index` в нумерации `1..n`):
   $$m = \min\{x_1, x_2, \dots, x_n\}$$
3. Размах массива (прямая задача):
   $$R = M - m$$
4. Наибольшее допустимое значение элемента при неизменном минимуме (обратная задача):
   $$L = m + D$$
5. Величина уменьшения каждого элемента, превышающего порог $L$ с учётом допуска $\varepsilon = 10^{-6}$ (`0.000001`):
   $$d_i = x_i - L, \quad \text{если } x_i > L + \varepsilon$$

Если ни один элемент не превышает $L + \varepsilon$, `change_count = 0` и `already_satisfied = true`.

### 2.2. Словесные алгоритмы

- **`parse(body)`**: проверяет, что тело запроса является корректным JSON-объектом `{...}`. Извлекает ключи `"data"` (массив строгих JSON-чисел без буквенного мусора вроде `5abc`) и `"desired_range"` (строгое JSON-число). Фиксирует флаги наличия полей (`has_data`, `has_desired_range`) и текст синтаксической ошибки (`parse_error`), если формат нарушен.
- **`validate(in)`**: до начала вычислений последовательно проверяет отсутствие `parse_error`, наличие обоих обязательных полей, диапазон размера массива `1 <= data.size() <= 100`, конечность всех элементов (`std::isfinite`) и условие `desired_range >= 0`. При первом нарушении возвращает текстовое описание ошибки (сервер отдаёт HTTP `400`).
- **`findMax(arr)` / `findMin(arr)`**: принимают первый элемент (индекс `0`) за текущий экстремум, затем в цикле `i = 1..n-1` сравнивают `arr[i] > arr[maxIndex]` (или `<` для минимума). Строгое сравнение гарантирует сохранение номера первого вхождения при дубликатах. Вычислительная сложность $O(n)$, без сортировки.
- **`calculate(in)`**: находит `maxIndex` и `minIndex`, вычисляет $R = M - m$ (прямая задача), затем вычисляет $L = m + D$ и в одном проходе по массиву формирует список корректировок `adjustments` для всех $x_i > L + 10^{-6}$ (обратная задача).
- **`to_json(out)`**: сериализует `Output` в JSON-объект с помощью `JObj` и `JArr` из `src/json.hpp`.

### 2.3. Блок-схема алгоритма по ГОСТ 19.701-90

Ниже приведена схема обработки запроса модулем `TaskVariant` (соответствие обозначений ГОСТ 19.701-90: овал — терминатор «Начало/Конец», параллелограмм — ввод/вывод, прямоугольник — процесс, прямоугольник с двойными вертикальными линиями — предопределённый процесс/вызов подпрограммы, ромб — решение, шестиугольник — граница цикла):

```mermaid
flowchart TD
    Start(["Начало: POST /works/calc-individual"])
    Parse[/"Ввод JSON: parse(req.body)"/]
    Val{"validate(in) == '' ?"}
    Err400[/"Вывод HTTP 400: {'error': err}"/]
    EndErr(["Конец (ошибка)"])

    CallMax[["maxIdx = findMax(data)"]]
    CallMin[["minIdx = findMin(data)"]]
    Direct["M = data[maxIdx]; m = data[minIdx]<br/>R = M - m; L = m + D; count = 0"]

    LoopStart{{"Цикл: i от 0 до n - 1"}}
    CheckEps{"data[i] > L + 1e-6 ?"}
    AddAdj["d = data[i] - L<br/>Добавить (i+1, data[i], d, L) в adjustments<br/>count = count + 1"]
    LoopEnd{{"Конец цикла по i"}}

    CheckZero{"count == 0 ?"}
    SatTrue["already_satisfied = true"]
    SatFalse["already_satisfied = false"]

    ToJson[["result = to_json(out)"]]
    SaveDB["INSERT INTO works (...)"]
    Resp200[/"Вывод HTTP 200: result"/]
    EndOk(["Конец"])

    Start --> Parse --> Val
    Val -- "Нет" --> Err400 --> EndErr
    Val -- "Да" --> CallMax --> CallMin --> Direct --> LoopStart
    LoopStart --> CheckEps
    CheckEps -- "Да" --> AddAdj --> LoopEnd
    CheckEps -- "Нет" --> LoopEnd
    LoopEnd -- "Следующий i" --> LoopStart
    LoopEnd -- "Цикл завершён" --> CheckZero
    CheckZero -- "Да" --> SatTrue --> ToJson
    CheckZero -- "Нет" --> SatFalse --> ToJson
    ToJson --> SaveDB --> Resp200 --> EndOk
```

---

## 3. Ручной расчёт контрольных примеров (глава 4 отчёта)

### Пример 1 — Контрольный пример из курсовой (наборы 1 и 2)
- **Вход:** `data = [12, -7, 45, 3.5, 45]`, `desired_range = 20`.
- **Прямая задача:**
  - `findMax`: первый максимум равен `45` на позиции `3` (`max_index = 3`).
  - `findMin`: минимум равен `-7` на позиции `2` (`min_index = 2`).
  - Размах: $R = 45 - (-7) = 52$.
- **Обратная задача:**
  - Допустимый порог: $L = -7 + 20 = 13$.
  - Проверка элементов ($x_i > 13 + 10^{-6}$):
    - $x_1 = 12 \le 13$ — не менять;
    - $x_2 = -7 \le 13$ — не менять;
    - $x_3 = 45 > 13$ -> уменьшить на $45 - 13 = 32$;
    - $x_4 = 3.5 \le 13$ — не менять;
    - $x_5 = 45 > 13$ -> уменьшить на $45 - 13 = 32$.
  - Итог: `change_count = 2`, `already_satisfied = false`.

### Пример 2 — Условие уже выполнено (набор 3 из курсовой)
- **Вход:** `data = [12, -7, 45, 3.5, 45]`, `desired_range = 100`.
- **Расчёт:** $L = -7 + 100 = 93$. Все элементы $\le 93$ -> `change_count = 0`, `already_satisfied = true`, `adjustments = []`.

### Пример 3 — Массив из 8 элементов (Приложение Б.1 курсовой)
- **Вход:** `data = [47, -100, 98, 54, -22, 6, 35, 18]`, `desired_range = 50`.
- **Расчёт:** $M = 98$ (#3), $m = -100$ (#2), $R = 198$, $L = -100 + 50 = -50$.
- Превышают $-50$ все элементы кроме №2 (`-100`):
  - #1 (`47`): уменьшить на `97`; #3 (`98`): на `148`; #4 (`54`): на `104`; #5 (`-22`): на `28`; #6 (`6`): на `56`; #7 (`35`): на `85`; #8 (`18`): на `68`.
- Итог: `change_count = 7`.

### Пример 4 — Граничные случаи
- `n = 1`: `data = [7]`, `desired_range = 0` -> $M = 7$ (#1), $m = 7$ (#1), $R = 0$, $L = 7$, `already_satisfied = true`, `change_count = 0`.
- `n = 100`: `data = [1, 2, ..., 100]`, `desired_range = 10` -> $M = 100$ (#100), $m = 1$ (#1), $R = 99$, $L = 11$, `change_count = 89` (элементы `12..100`).
- Допуск $\varepsilon = 10^{-6}$:
  - `data = [0.0, 1.0000005]`, `desired_range = 1.0` -> $1.0000005 \le 1.0 + 10^{-6}$ -> `change_count = 0`;
  - `data = [0.0, 1.000002]`, `desired_range = 1.0` -> $1.000002 > 1.0 + 10^{-6}$ -> `change_count = 1`.

---

## 4. Блок из 20 автотестов индивидуального модуля

Встроены в `GET /api/v1.1/admin/run-tests` (`src/routes/public.hpp`) вместе с 20 системными тестами (итого 40 проверок):

| № | Группа | Тест-кейс | Ожидание |
|---|---|---|---|
| 1 | Корректные | `Ind 01`: контрольный пример PDF — прямая задача | `max=45 (#3), min=-7 (#2), range=52` |
| 2 | Корректные | `Ind 02`: контрольный пример PDF — обратная задача (`D=20`) | `limit=13, change_count=2 (#3 и #5 на 32)` |
| 3 | Корректные | `Ind 03`: набор 3 PDF (`D=100`, изменения не нужны) | `limit=93, already_satisfied=true, change_count=0` |
| 4 | Корректные | `Ind 04`: Приложение Б.1 (8 элементов, `D=50`) | `max=98 (#3), min=-100 (#2), limit=-50, change_count=7` |
| 5 | Корректные | `Ind 05`: одинаковые отрицательные дробные (`[-2.5,-2.5,-2.5]`) | `range=0, already_satisfied=true` |
| 6 | Корректные | `Ind 06`: все отрицательные различные (`[-50.5,-10.2,-30.0]`) | `range=40.3, limit=-35.5, change_count=2` |
| 7 | Корректные | `Ind 07`: повторяющиеся экстремумы (`[5,-3,10,-3,10]`) | первые индексы `max_index=3, min_index=2` |
| 8 | Граничные | `Ind 08`: минимальный размер `n=1` (`[7]`, `D=0`) | `range=0, already_satisfied=true` |
| 9 | Граничные | `Ind 09`: максимальный размер `n=100` (`[1..100]`, `D=10`) | `range=99, limit=11, change_count=89` |
| 10 | Граничные | `Ind 10`: `desired_range=0` на различных числах (`[1,4,2]`) | `limit=1, change_count=2` |
| 11 | Граничные | `Ind 11`: `desired_range == range` (`[2,10,6]`, `D=8`) | `already_satisfied=true, change_count=0` |
| 12 | Граничные | `Ind 12`: допуск `EPS=1e-6` — внутри порога (`1.0000005`) | `change_count=0` |
| 13 | Граничные | `Ind 13`: допуск `EPS=1e-6` — выше порога (`1.000002`) | `change_count=1` |
| 14 | Неверные | `Ind 14`: пустой массив `data: []` | ошибка валидации (`400`) |
| 15 | Неверные | `Ind 15`: размер массива `n=101 > MAX_SIZE` | ошибка валидации (`400`) |
| 16 | Неверные | `Ind 16`: отрицательный `desired_range = -1` | ошибка валидации (`400`) |
| 17 | Неполные | `Ind 17`: отсутствует поле `data` | ошибка валидации (`400`) |
| 18 | Неполные | `Ind 18`: отсутствует поле `desired_range` | ошибка валидации (`400`) |
| 19 | Неверные | `Ind 19`: нечисловой элемент в `data` или строковый `desired_range` | ошибка парсинга/валидации (`400`) |
| 20 | Неверные/JSON | `Ind 20`: пустой/битый JSON (`""`, `"{}"`, `"{bad"`) + проверка `to_json()` | некорректные отклонены, JSON валиден |

---

## 5. Команды сборки, запуска и тестирования

### 5.1. macOS (текущий компьютер — без установки CMake)

```bash
# Сборка через Makefile (встроенный clang++ и системный SQLite3)
make

# Запуск сервера (http://localhost:8080)
./rest_server

# Во втором терминале — полный прогон E2E-тестов (RBAC + модуль + 40 автотестов)
bash tests/test_api.sh
```

Прямая команда компиляции без `make`:
```bash
clang++ -std=c++17 -O2 -Wall -Wextra main.cpp -lsqlite3 -pthread -o rest_server
```

### 5.2. Windows (VS Code + w64devkit / MSYS2 / WSL)

**Вариант A — w64devkit или MSYS2 (MinGW64, PowerShell в терминале VS Code):**
```powershell
# Внешние библиотеки скачивать не нужно: httplib.h уже в src/lib/,
# а на Windows 10/11 автоматически подхватывается встроенная winsqlite3.dll
# (или положите sqlite3.dll рядом с rest_server.exe).
cmake -B build -G Ninja
cmake --build build
.\build\rest_server.exe
```

**Вариант B — WSL (Ubuntu в терминале VS Code):**
```bash
sudo apt update && sudo apt install -y build-essential cmake sqlite3 libsqlite3-dev
cmake -B build
cmake --build build
./build/rest_server
```

### 5.3. Готовые команды `curl` для демонстрации на защите

```bash
# 1. Проверка работоспособности сервера
curl -i http://localhost:8080/health

# 2. Логин под обычным пользователем (user1) и администратором (admin1)
USER_TOKEN=$(curl -s -X POST http://localhost:8080/api/v1.1/auth/login \
  -H "Content-Type: application/json" \
  -d '{"username":"user1","password":"user1"}' | python3 -c "import json,sys; print(json.load(sys.stdin)['token'])")

ADMIN_TOKEN=$(curl -s -X POST http://localhost:8080/api/v1.1/auth/login \
  -H "Content-Type: application/json" \
  -d '{"username":"admin1","password":"admin1"}' | python3 -c "import json,sys; print(json.load(sys.stdin)['token'])")

# 3. Прямая + обратная задача поиска экстремумов (контрольный пример из курсовой)
curl -i -X POST http://localhost:8080/api/v1.1/works/calc-individual \
  -H "Authorization: Bearer $USER_TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":[12,-7,45,3.5,45],"desired_range":20}'

# 4. Проверка валидации (400 Bad Request с точным описанием ошибки)
curl -i -X POST http://localhost:8080/api/v1.1/works/calc-individual \
  -H "Authorization: Bearer $USER_TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"data":[12,-7,45],"desired_range":-5}'

# 5. Личная история расчётов пользователя
curl -i http://localhost:8080/api/v1.1/works/history-individual?limit=5 \
  -H "Authorization: Bearer $USER_TOKEN"

# 6. Проверка RBAC: без токена -> 401; обычный user1 на админ-маршрут -> 403
curl -i http://localhost:8080/api/v1.1/auth/users
curl -i http://localhost:8080/api/v1.1/auth/users -H "Authorization: Bearer $USER_TOKEN"

# 7. Проверка исправленного RBAC: admin1 не может сменить пароль owner1 -> 403
curl -i -X PUT http://localhost:8080/api/v1.1/auth/users/password \
  -H "Authorization: Bearer $ADMIN_TOKEN" \
  -H "Content-Type: application/json" \
  -d '{"username":"owner1","new_password":"hacked"}'

# 8. Запуск всех 40 встроенных автотестов (20 системных + 20 модульных)
curl -s http://localhost:8080/api/v1.1/admin/run-tests \
  -H "Authorization: Bearer $ADMIN_TOKEN" | python3 -m json.tool
```

### 5.4. Работа с Git и `.gitignore`

В `.gitignore` исключены:
- бинарники и артефакты компиляции (`rest_server`, `*.exe`, `*.o`, `*.obj`, `build/`, `CMakeFiles/`, `CMakeCache.txt`, `build.ninja`);
- файлы базы данных SQLite (`data/rest.db`, `*.db`, `*.db-journal`, `*.db-wal`, `*.db-shm`);
- локальные конфиги IDE и ОС (`.vscode/`, `.idea/`, `.env`, `.DS_Store`).

Команды для дальнейшего обновления репозитория на GitHub:
```bash
git status
git add .
git commit -m "Описание изменений"
git push
```
