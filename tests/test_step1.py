"""Integration checks. Start via tests/run_step1.py."""
from pathlib import Path
import os
import re
import json
import subprocess
import time
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor

DB = os.environ["GUARD_TEST_DB"]
if not re.fullmatch("guardtest[0-9a-f]{12}", DB):
    raise ValueError("Expected disposable database")
BASE = "http://127.0.0.1:" + str(int(os.environ["GUARD_TEST_PORT"]))
opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
fails = 0


def call(path, body=None, method="POST", raw=None):
    data = raw if raw is not None else (json.dumps(body or {}).encode() if method == "POST" else None)
    req = urllib.request.Request(BASE + path, data=data, method=method,
                                 headers={"Content-Type": "application/json"})
    try:
        with opener.open(req, timeout=10) as r:
            return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e:
        return e.code, json.loads(e.read() or b"{}")


def check(name, cond, info=""):
    global fails
    print(("OK   " if cond else "FAIL ") + name + ("" if cond else f"  -> {info}"))
    if not cond:
        fails += 1


def sql(q):
    return subprocess.run([os.environ["GUARD_MYSQL"], "--no-defaults", "-h127.0.0.1", "-P3306",
                           "-u" + DB, DB, "-N", "-e", q], stdout=subprocess.PIPE, check=True, encoding="utf8").stdout.strip()


def st(path, body):
    return call(path, body)[1].get("status")

tokens_path = Path(os.environ["GUARD_TOKENS"])


def ping_all(tokens):
    for client, token in tokens.items():
        check("ping " + client + " " + os.environ["GUARD_PHASE"],
              st("/api/user/ping", {"token": token}) == 0)


def login_client(account):
    client, login, password = account
    result = call("/api/user/login", dict(client=client, login=login, password=password))[1]
    if "token" not in result:
        raise RuntimeError((client, result))
    return client, result["token"]


def simultaneous_login():
    with ThreadPoolExecutor(max_workers=3) as pool:
        return dict(pool.map(login_client, [
            ("admin", "admin", "AdminPass123"),
            ("web", "petrenko", "Manager123"),
            ("android", "geo1", "Geologist2"),
        ]))


if os.environ["GUARD_PHASE"] == "restart":
    tokens = json.loads(tokens_path.read_text())
    ping_all(tokens)
    # --- Восстановление после обрыва соединений с БД
    ids = sql(f"SELECT GROUP_CONCAT(id) FROM information_schema.processlist WHERE user = '{DB}' AND db = '{DB}' AND id <> CONNECTION_ID()")
    check("пул тестовой БД найден", bool(ids))
    for i in filter(None, ids.split(",")):
        sql(f"KILL {i}")
    r = call("/api/user/ping", {"token": tokens["web"]})[1]
    check("после KILL всех соединений БД сервер отвечает", r["status"] in (0, -1), r)
    r = call("/api/user/ping", {"token": tokens["web"]})[1]
    check("...и следующий запрос уже успешен", r["status"] == 0, r)
    tokens = simultaneous_login()
    ping_all(tokens)
    with ThreadPoolExecutor(max_workers=12) as pool:
        statuses = list(pool.map(lambda t: st("/api/user/ping", {"token": t}), list(tokens.values()) * 10))
    check("parallel ping after MySQL disconnect", all(x == 0 for x in statuses), statuses)
    sys.exit(bool(fails))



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


def device_status(token=ADM, serial="2100005"):
    return call("/api/device/status", {"token": token, "serial": serial})[1]


check("device/status forbidden", device_status(MGR)["status"] == -3)
check("device/status unknown", device_status(serial="000")["status"] == -4)
r = device_status()
check("device/status new", r["device"]["id"] == DEV_ID and r["active_session"] is None
      and r["last_session_id"] is None and r["flash_rescue_required"] is False)

issue = dict(token=ADM, serial="2100009", user_id=CUSTOMS_ID)
check("open wrong role", st("/api/session/open", dict(issue, user_id=MANAGER_ID)) == -19)
with ThreadPoolExecutor(4) as pool:
    attempts = list(pool.map(lambda _: call("/api/session/open", issue)[1], range(4)))
check("single concurrent issue", sorted(x["status"] for x in attempts) == [-12,-12,-12,0],
      [x["status"] for x in attempts])
opened = next(x for x in attempts if x["status"] == 0)
check("session token string", isinstance(opened["session_token"], str))
check("operator already busy", st("/api/session/open", dict(issue, serial="2100005")) == -11)
ref = dict(token=ADM, session_id=opened["session_id"])
from uuid import uuid4
from datetime import datetime, timedelta

phone = call("/api/user/login", dict(login="ivanenko", password="NewCustoms1", client="android"))[1]["token"]
attach = call("/api/session/attach", dict(token=phone, serial="2100009"))[1]
check("attach issued device", attach["session_token"] == opened["session_token"])
check("attach free device", st("/api/session/attach", dict(token=phone, serial="2100005")) == -17)
measure = "/api/measurements/upload"
def point(i):
    return dict(timestamp=(datetime(2026, 12, 14, 1) + timedelta(seconds=i)).isoformat() + "Z",
                lat=49.8412, lon=-24.0315, der=0.18, dose=12.5, acc_time=4294967295,
                battery_percent=100, alarm_triggered=255, state=255, units=0, rad_type=0)

def series(*items):
    return dict(token=phone, session_id=attach["session_id"],
                session_token=attach["session_token"], measurements=list(items))

one = series(point(0))
check("measurement admin", st(measure, dict(one, token=ADM)) == -3)
check("measurement wrong secret", st(measure, dict(one, session_token="wrong")) == -15)
check("measurement empty", st(measure, series()) == -16)
check("measurement oversized", st(measure, series(*([point(0)]*501))) == -21)
for key, value in [("lat", None), ("lon", 181), ("battery_percent", 101), ("der", -1),
                   ("timestamp", "2026-02-29T01:00:00Z"), ("timestamp", "2026-12-14T01:00:00"),
                   ("state", 256), ("acc_time", 4294967296), ("dose", "0.1")]:
    check("invalid measurement " + key, st(measure, series(point(0), dict(point(1), **{key:value}))) == -16)
with ThreadPoolExecutor(4) as pool:
    receipts = list(pool.map(lambda _: call(measure, one)[1], range(4)))
check("measurement concurrent retries", sorted(r.get("accepted", -1) for r in receipts)==[0,0,0,1], receipts)
check("measurement same second", call(measure, series(point(0), point(1), dict(point(1), der=5)))[1]
      == dict(status=0, accepted=1, duplicate_count=2))
batch = series(*(dict(point(i), lat=None, lon=None) for i in range(2,502)))
check("measurement 500 offline points", call(measure, batch)[1] == dict(status=0, accepted=500, duplicate_count=0))
for _ in range(30):
    if sql("SELECT COUNT(*) FROM measurements") == "502":
        break
    time.sleep(.15)
check("measurement committed retry", call(measure, batch)[1] == dict(status=0, accepted=0, duplicate_count=500))
check("measurement values", sql("SELECT COUNT(*) FROM measurements WHERE acc_time=4294967295 AND state=255 "
      "AND alarm_triggered=255 AND battery_percent=100 AND lat IS NULL AND lon IS NULL")=="500")
check("measurement UTC and GPS", sql("SELECT COUNT(*) FROM measurements WHERE timestamp='2026-12-14 01:00:01' "
      "AND lat=49.8412 AND lon=-24.0315 AND DER<1")=="1")

upload = "/api/events/upload"
def sample(i):
    return dict(event_type=5, device_time=(datetime(2026,12,14,1)+timedelta(seconds=i)).isoformat(),
                lat_raw="49485034N", lon_raw="050341234E", der=0.61, dose=12.5, acc_time=30)

def packet(count, usb=False):
    body = dict(ref, source="usb" if usb else "bt", package_id=str(uuid4()), client_notes=["тест"],
                events=[sample(i) if usb else dict(sample(i), event_num=i) for i in range(count)])
    if not usb:
        body.update(token=phone, session_token=attach["session_token"])
    return body

bt = packet(100)
check("wrong session token", st(upload,dict(bt,session_token="bad")) == -15)
check("wrong transport", st(upload,dict(bt,source="usb")) == -3)
check("package limit", st(upload,packet(501)) == -21)
def send(body):
    response = call(upload,body)[1]
    check("upload success", response["status"]==0, response)
    return response

first = send(bt)
check("phone 100", first["uploaded_count"]==100, first)
check("repeat after lost reply", send(bt)["duplicate_count"]==100)
check("package changed", st(upload,dict(bt,events=[sample(1)]))==-16)
usb = packet(113,True)
for e in usb["events"]:
    e.update(lat_raw="49 48.5034N", lon_raw="050 34.1234E", der=0.6100000143051147)
extra = send(usb)
check("USB adds 13", extra["uploaded_count"]==13 and extra["duplicate_count"]==100,extra)
check("113 in DB", sql("SELECT COUNT(*) FROM device_events")=="113")
check("UTC crosses date", sql("SELECT MIN(timestamp) FROM device_events")=="2026-12-13 23:00:00")
mix = dict(packet(1), events=[dict(sample(1), dose=13, acc_time=4294967295,lat_raw="0",lon_raw="0"),
       dict(sample(2),event_type=10),dict(sample(3),device_time="2025-02-29T00:00:00"),dict(sample(4),lat_raw="bad")])
partial=send(mix)
check("partial rejection", partial["uploaded_count"]==1 and [e["index"] for e in partial["rejected"]]==[1,2,3],partial)
check("uint32 and no GPS",sql("SELECT COUNT(*) FROM device_events WHERE lat IS NULL AND acc_time=4294967295")=="1")
parallel = dict(packet(1),events=[sample(999)])
with ThreadPoolExecutor(4) as pool:
    replies=list(pool.map(lambda _: send(parallel),range(4)))
check("concurrent replay",sum(x["uploaded_count"] for x in replies)==1 and sum(x["duplicate_count"] for x in replies)==3)
force = dict(ref, reason="lost")
check("force forbidden", st("/api/session/force_close", dict(force, token=MGR)) == -3)
check("force requires reason", st("/api/session/force_close", ref) == -16)
check("no early erase", st("/api/session/flash_cleared", ref) == -16)
for _ in range(2):
    check("force idempotent", call("/api/session/force_close", force)[1]["session_status"] == "force_closed")
check("force audited once", sql("SELECT COUNT(*) FROM audit_log WHERE action='session.force_close'") == "1")
check("force preserves flash", device_status(serial="2100009")["flash_rescue_required"])
check("measurement closed", st(measure, series(point(999))) == -14)
check("closed upload", send(dict(packet(1),events=[sample(2000)]))["uploaded_count"]==1)
sql(f"UPDATE sessions SET end_time=UTC_TIMESTAMP()-INTERVAL 25 HOUR WHERE id={ref['session_id']}")
check("expired phone", st(upload,bt)==-14)
check("AP late USB", send(usb)["duplicate_count"]==113)
new_id = call("/api/session/open", issue)[1]["session_id"]
call("/api/session/force_close", force)
check("stale close leaves new issue active", device_status(serial="2100009")["active_session"]["session_id"] == new_id)
secret = call("/api/session/attach", dict(token=phone,serial="2100009"))[1]["session_token"]
second_session = dict(one, session_id=new_id, session_token=secret)
check("measurement same UTC second in next session",
      call(measure, second_session)[1] == dict(status=0, accepted=1, duplicate_count=0))
check("measurement previous secret", st(measure, dict(one, session_id=new_id)) == -15)
rescue = dict(packet(1), session_id=new_id, session_token=secret, rescue_session_id=ref["session_id"], events=[sample(3000)])
check("rescue accepted", send(rescue)["uploaded_count"]==1)
check("rescue target", sql("SELECT session_id FROM upload_packages WHERE package_id='%s'" % rescue["package_id"])==str(ref["session_id"]))
cleared = call("/api/session/flash_cleared", ref)[1]
check("erase idempotent", cleared["flash_cleared_at"] == call("/api/session/flash_cleared", ref)[1]["flash_cleared_at"])
check("rescue after erase", st(upload,dict(rescue,package_id=str(uuid4())))==-15)
check("invalid UUID", st(upload,dict(usb,package_id="x"*36))==-16)
check("500 USB", send(packet(500,True))["duplicate_count"]==113)
end_ref = dict(ref, session_id=new_id)
ended = call("/api/session/end", end_ref)[1]
for _ in range(30):
    if sql(f"SELECT COUNT(*) FROM measurements WHERE session_id={new_id}") == "1":
        break
    time.sleep(.15)
check("measurement retained across close", sql("SELECT COUNT(DISTINCT session_id) FROM measurements "
      "WHERE timestamp='2026-12-14 01:00:00'") == "2")
check("end idempotent", ended["session_status"] == "closed" and ended == call("/api/session/end", end_ref)[1])
check("confirm erase", st("/api/session/flash_cleared", end_ref) == 0)

sql(f"INSERT INTO sessions (device_id, user_id, session_uid, start_time) VALUES ({DEV_ID}, {CUSTOMS_ID}, 777, UTC_TIMESTAMP())")
r = device_status()
check("device/status active", r["active_session"]["user_id"] == CUSTOMS_ID
      and r["active_session"]["session_id"] == r["last_session_id"]
      and r["flash_rescue_required"] is False)

r = call("/api/device/list", {"token": MGR})[1]
d = {i["serial"]: i for i in r["items"]}
check("device/list руководителем, активная сессия видна",
      r["status"] == 0 and d["2100005"]["active_session"]["user_name"] == "Іваненко Петро" and d["2100009"]["active_session"] is None, r)
check("device/list: name и battery", d["2100005"]["name"] == "ДКС-01" and d["2100005"]["battery"] == "Li-Ion18650 5", d)
check("device/edit неизвестный -> -4", st("/api/device/edit", {"token": ADM, "serial": "000"}) == -4)
r = call("/api/device/edit", {"token": ADM, "serial": "2100005", "status": 1, "last_maintenance": "2026-12-14"})[1]
check("перевод в обслуживание закрывает активную сессию", r["status"] == 0 and r["force_closed_sessions"] == 1, r)
check("сессия force_closed в БД", sql("SELECT status, closed_by FROM sessions WHERE session_uid = 777") == "force_closed\tadmin")
r = device_status()
check("device/status rescue", r["active_session"] is None and r["device"]["maintenance"] is True
      and r["flash_rescue_required"] is True)
sql("UPDATE sessions SET flash_cleared_at = UTC_TIMESTAMP() WHERE session_uid = 777")
check("device/status cleared", device_status()["flash_rescue_required"] is False)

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
tokens = simultaneous_login()
ping_all(tokens)
tokens_path.write_text(json.dumps(tokens))
print("FAILED:", fails)
sys.exit(1 if fails else 0)
