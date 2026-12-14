"""Проверка шага 1 сервера Guarder: вход, токены, пользователи, приборы, ошибки.

Запуск на чистой базе (db/001_schema.sql), сервер слушает 127.0.0.1:18080 без TLS,
пароль admin задан командой `gusard --set-password admin` как AdminPass123.
Часть проверок читает базу напрямую через `sudo mysql guard`.
    python3 tests/test_step1.py
"""
import json
import subprocess
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor

BASE = "http://127.0.0.1:18080"
fails = 0


def call(path, body=None, method="POST", raw=None):
    data = raw if raw is not None else (json.dumps(body or {}).encode() if method == "POST" else None)
    req = urllib.request.Request(BASE + path, data=data, method=method,
                                 headers={"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=10) as r:
            return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")


def check(name, cond, info=""):
    global fails
    print(("OK   " if cond else "FAIL ") + name + ("" if cond else f"  -> {info}"))
    if not cond:
        fails += 1


def sql(q):
    return subprocess.run(["sudo", "-n", "mysql", "guard", "-N", "-e", q], capture_output=True, text=True).stdout.strip()


def st(path, body):
    return call(path, body)[1].get("status")


# --- Общая обработка запросов
code, r = call("/api/user/ping", method="GET")
check("GET -> 405", code == 405 and r["status"] == -16, (code, r))
code, r = call("/api/nope", {})
check("неизвестный эндпоинт -> -16", r["status"] == -16, r)
code, r = call("/api/user/login", raw=b"{not json")
check("не JSON -> -16", r["status"] == -16, r)
code, r = call("/api/user/login", raw=b"[1,2]")
check("JSON не объект -> -16", r["status"] == -16, r)
code, r = call("/api/user/login", raw=b'{"x":"' + b"a" * 1_100_000 + b'"}')
check("тело > 1 МБ -> -21", r["status"] == -21, r)

# --- Вход администратора
r = call("/api/user/login", {"login": "admin", "password": "AdminPass123"})[1]
check("вход без client -> -16 field=client", r["status"] == -16 and r.get("field") == "client", r)
r = call("/api/user/login", {"login": "admin", "password": "wrong-pass", "client": "admin"})[1]
check("неверный пароль -> -7", r["status"] == -7, r)
r = call("/api/user/login", {"login": "admin", "password": "AdminPass123", "client": "android"})[1]
check("админ в android -> -3", r["status"] == -3, r)
r = call("/api/user/login", {"login": "admin", "password": "AdminPass123", "client": "admin"})[1]
check("вход админа -> 0, токен 64 hex", r["status"] == 0 and len(r["token"]) == 64, r)
check("ответ входа: user, settings, server_time",
      r["user"]["login"] == "admin" and r["settings"]["threshold"] == 0.3 and r["server_time"].endswith("Z"), r)
check("срок admin 12 ч", r["expires_in"] == 12 * 3600, r)
ADM = r["token"]
r = call("/api/user/login", {"login": "admin", "password": "AdminPass123", "client": "web"})[1]
check("вход админа во Viewer: срок 30 мин", r["status"] == 0 and r["expires_in"] == 1800, r)
ADM_WEB = r["token"]
check("в БД хранится хеш, а не токен", sql(f"SELECT COUNT(*) FROM auth_tokens WHERE HEX(token_hash) = UPPER('{ADM}')") == "0")

r = call("/api/user/ping", {"token": ADM})[1]
check("ping -> 0", r["status"] == 0 and r["user"]["role"] == 0 and "token" not in r, r)
check("ping с мусорным токеном -> -2", st("/api/user/ping", {"token": "abc"}) == -2)
check("ping без токена -> -2", st("/api/user/ping", {}) == -2)

# --- Пользователи
check("короткий пароль -> -16", st("/api/user/create", {"token": ADM, "login": "x1", "password": "123", "name": "X", "role": 1}) == -16)
check("неизвестная роль -> -16", st("/api/user/create", {"token": ADM, "login": "x1", "password": "Password1", "name": "X", "role": 3}) == -16)
check("роль строкой -> -16", st("/api/user/create", {"token": ADM, "login": "x1", "password": "Password1", "name": "X", "role": "1"}) == -16)
r = call("/api/user/create", {"token": ADM, "login": "ivanenko", "password": "Customs123", "name": "Іваненко Петро", "role": 1, "phone": "+380501112233"})[1]
check("создание таможенника", r["status"] == 0 and r["user_id"] > 0, r)
CUSTOMS_ID = r["user_id"]
check("повтор логина -> -16 field=login", call("/api/user/create", {"token": ADM, "login": "ivanenko", "password": "Customs123", "name": "X", "role": 1})[1].get("field") == "login")
r = call("/api/user/create", {"token": ADM, "login": "petrenko", "password": "Manager123", "name": "Петренко", "role": 2})[1]
MANAGER_ID = r["user_id"]
r = call("/api/user/create", {"token": ADM, "login": "geo1", "password": "Geologist1", "name": "Геолог", "role": 4})[1]
check("создание геолога (роль 4)", r["status"] == 0, r)
GEO_ID = r["user_id"]

r = call("/api/user/login", {"login": "ivanenko", "password": "Customs123", "client": "android"})[1]
check("таможенник в android -> 0", r["status"] == 0 and r["settings"]["can_start_session"] is False, r)
CUST = r["token"]
check("срок android 12 ч", r["expires_in"] == 12 * 3600, r)
check("таможенник во Viewer -> -3", st("/api/user/login", {"login": "ivanenko", "password": "Customs123", "client": "web"}) == -3)
r = call("/api/user/login", {"login": "geo1", "password": "Geologist1", "client": "android"})[1]
check("геолог: can_start_session = true", r["settings"]["can_start_session"] is True and r["settings"]["allow_takeover"] is True, r)
r = call("/api/user/login", {"login": "petrenko", "password": "Manager123", "client": "web"})[1]
MGR = r["token"]
check("руководитель во Viewer -> 0", r["status"] == 0, r)
check("руководитель: user/list -> -3", st("/api/user/list", {"token": MGR}) == -3)
r = call("/api/user/directory", {"token": MGR, "roles": [1, 4]})[1]
check("руководитель: user/directory без телефонов",
      r["status"] == 0 and len(r["items"]) == 2 and all("phone" not in i for i in r["items"]), r)
check("таможенник: user/directory -> -3", st("/api/user/directory", {"token": CUST}) == -3)
r = call("/api/user/list", {"token": ADM})[1]
names = {i["login"]: i for i in r["items"]}
check("user/list: кириллица и телефон", names["ivanenko"]["name"] == "Іваненко Петро" and names["ivanenko"]["phone"] == "+380501112233", r)

# Один токен на тип клиента
r1 = call("/api/user/login", {"login": "admin", "password": "AdminPass123", "client": "admin"})[1]
check("повторный вход admin выбивает прежний admin-токен (-9: устройство не указано)", st("/api/user/ping", {"token": ADM}) == -9)
check("...но не web-токен того же человека", st("/api/user/ping", {"token": ADM_WEB}) == 0)
ADM = r1["token"]

# Смена своего пароля
check("свой пароль: неверный старый -> -7", st("/api/user/edit", {"token": CUST, "old_password": "nope", "password": "NewCustoms1"}) == -7)
check("свой пароль: короткий -> -16", st("/api/user/edit", {"token": CUST, "old_password": "Customs123", "password": "short"}) == -16)
check("свой пароль: верно -> 0", st("/api/user/edit", {"token": CUST, "old_password": "Customs123", "password": "NewCustoms1"}) == 0)
check("после смены пароля старый токен -> -2", st("/api/user/ping", {"token": CUST}) == -2)
r = call("/api/user/login", {"login": "ivanenko", "password": "NewCustoms1", "client": "android"})[1]
CUST = r["token"]
check("вход с новым паролем", r["status"] == 0, r)
check("таможенник: чужие данные -> -3", st("/api/user/edit", {"token": CUST, "user_id": MANAGER_ID, "name": "X"}) == -3)

# Админ меняет пользователя
check("админ: имя и право на порог", st("/api/user/edit", {"token": ADM, "user_id": MANAGER_ID, "name": "Петренко О.", "can_edit_threshold": True}) == 0)
r = call("/api/user/ping", {"token": MGR})[1]
check("руководитель видит can_edit_threshold = true, токен цел", r["status"] == 0 and r["settings"]["can_edit_threshold"] is True and r["user"]["name"] == "Петренко О.", r)
check("админ не может деактивировать себя", st("/api/user/edit", {"token": ADM, "user_id": int(sql("SELECT id FROM users WHERE login='admin'")), "is_active": False}) == -16)
check("несуществующий пользователь -> -19", st("/api/user/edit", {"token": ADM, "user_id": 9999, "name": "X"}) == -19)
check("деактивация таможенника", st("/api/user/edit", {"token": ADM, "user_id": CUSTOMS_ID, "is_active": False}) == 0)
check("токен деактивированного -> -2", st("/api/user/ping", {"token": CUST}) == -2)
check("вход деактивированного -> -7", st("/api/user/login", {"login": "ivanenko", "password": "NewCustoms1", "client": "android"}) == -7)
call("/api/user/edit", {"token": ADM, "user_id": CUSTOMS_ID, "is_active": True})

# Блокировка после 5 неудач
for _ in range(5):
    call("/api/user/login", {"login": "geo1", "password": "bad-password", "client": "android"})
r = call("/api/user/login", {"login": "geo1", "password": "Geologist1", "client": "android"})[1]
check("после 5 неудач даже верный пароль -> -18 с retry_after", r["status"] == -18 and 0 < r.get("retry_after", 0) <= 900, r)
check("сброс пароля админом снимает блокировку", st("/api/user/edit", {"token": ADM, "user_id": GEO_ID, "password": "Geologist2"}) == 0)
check("вход после сброса", st("/api/user/login", {"login": "geo1", "password": "Geologist2", "client": "android"}) == 0)

# --- Приборы
r = call("/api/device/add", {"token": ADM, "serial": "2100005", "name": "ДКС-01", "battery": "Li-Ion18650 5", "calibration_date": "2026-03-01"})[1]
check("device/add", r["status"] == 0 and r["device_id"] > 0, r)
DEV_ID = r["device_id"]
check("device/add повтор -> -16 field=serial", call("/api/device/add", {"token": ADM, "serial": "2100005"})[1].get("field") == "serial")
check("device/add кривая дата -> -16", st("/api/device/add", {"token": ADM, "serial": "2100006", "calibration_date": "01.03.2026"}) == -16)
check("device/add руководителем -> -3", st("/api/device/add", {"token": MGR, "serial": "2100007"}) == -3)
call("/api/device/add", {"token": ADM, "serial": "2100009"})
sql(f"INSERT INTO sessions (device_id, user_id, session_uid, start_time) VALUES ({DEV_ID}, {CUSTOMS_ID}, 777, UTC_TIMESTAMP())")
r = call("/api/device/list", {"token": MGR})[1]
d = {i["serial"]: i for i in r["items"]}
check("device/list руководителем, активная сессия видна",
      r["status"] == 0 and d["2100005"]["active_session"]["user_name"] == "Іваненко Петро" and d["2100009"]["active_session"] is None, r)
check("device/list: name и battery", d["2100005"]["name"] == "ДКС-01" and d["2100005"]["battery"] == "Li-Ion18650 5", d)
check("device/edit неизвестный -> -4", st("/api/device/edit", {"token": ADM, "serial": "000"}) == -4)
r = call("/api/device/edit", {"token": ADM, "serial": "2100005", "status": 1, "last_maintenance": "2026-12-14"})[1]
check("перевод в обслуживание закрывает активную сессию", r["status"] == 0 and r["force_closed_sessions"] == 1, r)
check("сессия force_closed в БД", sql("SELECT status, closed_by FROM sessions WHERE session_uid = 777") == "force_closed\tadmin")
check("device/edit: пустое имя очищает поле", st("/api/device/edit", {"token": ADM, "serial": "2100005", "name": ""}) == 0 and
      sql("SELECT name IS NULL FROM devices WHERE ser_num = '2100005'") == "1")

r = call("/api/session/list", {"token": MGR, "limit": 10})[1]
check("session/list", r["status"] == 0 and r["items"][0]["status"] == "force_closed" and r["next_cursor"] is None, r)
check("session/list неверный status -> -16", st("/api/session/list", {"token": MGR, "status": ["open"]}) == -16)

# --- Параллельные запросы и выход
with ThreadPoolExecutor(30) as ex:
    res = list(ex.map(lambda _: st("/api/user/ping", {"token": MGR}), range(60)))
check("60 параллельных ping (пул 4 соединения)", all(x == 0 for x in res), res)
check("logout -> 0", st("/api/user/logout", {"token": MGR}) == 0)
check("после logout токен -> -2", st("/api/user/ping", {"token": MGR}) == -2)

# --- Восстановление после обрыва соединений с БД
sql("KILL CONNECTION_ID()")  # no-op, просто проверка доступа
ids = sql("SELECT GROUP_CONCAT(id) FROM information_schema.processlist WHERE user = 'guard'")
for i in filter(None, ids.split(",")):
    sql(f"KILL {i}")
r = call("/api/user/ping", {"token": ADM_WEB})[1]
check("после KILL всех соединений БД сервер отвечает", r["status"] in (0, -1), r)
r = call("/api/user/ping", {"token": ADM_WEB})[1]
check("...и следующий запрос уже успешен", r["status"] == 0, r)

check("аудит пишется", int(sql("SELECT COUNT(*) FROM audit_log WHERE action IN ('user.login','user.login_failed','user.create','device.edit')")) > 10)
# --- Один логин на двух телефонах: побеждает последний вход, прежний получает -9
G = {"login": "geo1", "password": "Geologist2", "client": "android"}
a1 = call("/api/user/login", dict(G, device_uid="phone-A"))[1]["token"]
a2 = call("/api/user/login", dict(G, device_uid="phone-A"))[1]["token"]
check("тот же телефон вошёл заново: старый токен -2", st("/api/user/ping", {"token": a1}) == -2)
check("новый токен того же телефона работает", st("/api/user/ping", {"token": a2}) == 0)
b1 = call("/api/user/login", dict(G, device_uid="phone-B"))[1]["token"]
r = call("/api/user/ping", {"token": a2})[1]
check("вход с другого телефона: прежний получает -9 и время", r["status"] == -9 and r.get("displaced_at", "").endswith("Z"), r)
check("второй телефон работает", st("/api/user/ping", {"token": b1}) == 0)
w = call("/api/user/login", {"login": "admin", "password": "AdminPass123", "client": "web"})[1]["token"]
check("вход в другой клиент не выбивает телефон", st("/api/user/ping", {"token": b1}) == 0)
c1 = call("/api/user/login", G)[1]["token"]
check("вход без device_uid тоже считается другим устройством", st("/api/user/ping", {"token": b1}) == -9)
check("в аудите есть user.displaced", int(sql("SELECT COUNT(*) FROM audit_log WHERE action = 'user.displaced'")) >= 2)
call("/api/user/logout", {"token": c1})
check("после logout -2, а не -9", st("/api/user/ping", {"token": c1}) == -2)
d1 = call("/api/user/login", dict(G, device_uid="phone-A"))[1]["token"]
call("/api/user/edit", {"token": w, "user_id": int(sql("SELECT id FROM users WHERE login='geo1'")), "password": "Geologist2"})
check("после смены пароля админом -2, а не -9", st("/api/user/ping", {"token": d1}) == -2)
check("device_uid длиннее 64 -> -16", st("/api/user/login", dict(G, device_uid="x" * 65)) == -16)

print()
print("FAILED:", fails)
sys.exit(1 if fails else 0)
