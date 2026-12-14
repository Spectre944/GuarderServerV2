#!/usr/bin/env python3
"""Консоль для ручной проверки сервера Guarder (gusard).

Только стандартная библиотека Python 3.8+, ставить ничего не нужно. Работает в Windows и Linux.

Запуск:
    python guarder_cli.py --url https://server:8443
    python guarder_cli.py --url https://server:8443 --ca cert.pem      # самоподписанный сертификат
    python guarder_cli.py --url https://192.168.1.10:8443 --insecure   # без проверки сертификата (только для отладки)
    python guarder_cli.py --url http://127.0.0.1:18080 -c "login admin" -c "devices"

Внутри наберите help — список команд. Значения пишутся как ключ=значение:
    user-add login=geo1 name="Іван Петренко" role=4
    device-edit serial=GRD-0001 status=2
    call user/ping
    call session/list {"status": ["active"], "limit": 5}
"""
import argparse
import getpass
import json
import os
import shlex
import socket
import ssl
import statistics
import sys
import threading
import time
import urllib.error
import urllib.request
import cmd
from concurrent.futures import ThreadPoolExecutor

CODES = {
    0: "OK", -1: "внутренняя ошибка сервера", -2: "токен недействителен или истёк", -3: "нет прав",
    -4: "прибор не найден", -5: "нужно подтверждение", -6: "нужно подтверждение",
    -7: "неверный логин или пароль", -8: "сессия уже есть", -9: "вошли на другом устройстве", -10: "код -10", -11: "код -11",
    -12: "код -12", -13: "Live: данные слишком старые", -14: "код -14", -15: "код -15",
    -16: "неверный запрос", -17: "код -17", -18: "вход заблокирован", -19: "не найдено",
    -20: "сервер на обслуживании", -21: "тело запроса слишком большое",
}

ROLES = {0: "админ", 1: "таможня", 2: "руководитель", 4: "геолог"}
DEVICE_STATUS = {0: "в работе", 1: "обслуживание", 2: "списан"}

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")


class Api:
    def __init__(self, url, ssl_ctx, timeout=15, proxy=None):
        self.url = url.rstrip("/")
        self.ctx = ssl_ctx
        # По умолчанию без прокси: иначе Python берёт прокси из настроек Windows или HTTPS_PROXY
        # даже для localhost, и прокси отвечает «Tunnel connection failed: 403».
        proxies = {"http": proxy, "https": proxy} if proxy else {}
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler(proxies),
                                                  urllib.request.HTTPSHandler(context=ssl_ctx))
        self.timeout = timeout
        self.token = None
        self.client = None
        self.verbose = False

    def raw(self, endpoint, body):
        """Отправляет POST, возвращает (http_code, ответ JSON или None, время в мс, текст)."""
        path = endpoint if endpoint.startswith("/") else "/api/" + endpoint.lstrip("/")
        data = json.dumps(body, ensure_ascii=False).encode("utf-8")
        req = urllib.request.Request(self.url + path, data=data, method="POST",
                                     headers={"Content-Type": "application/json"})
        t0 = time.perf_counter()
        try:
            with self.opener.open(req, timeout=self.timeout) as r:
                code, text = r.status, r.read()
        except urllib.error.HTTPError as e:
            code, text = e.code, e.read()
        ms = (time.perf_counter() - t0) * 1000
        text = text.decode("utf-8", errors="replace")
        try:
            obj = json.loads(text) if text else None
        except ValueError:
            obj = None
        return code, obj, ms, text

    def call(self, endpoint, body=None, auth=True):
        body = dict(body or {})
        if auth and self.token and "token" not in body:
            body["token"] = self.token
        if self.verbose:
            shown = {k: ("***" if k in ("token", "password", "old_password") else v) for k, v in body.items()}
            print(f"→ POST {endpoint} {json.dumps(shown, ensure_ascii=False)}")
        code, obj, ms, text = self.raw(endpoint, body)
        if self.verbose:
            print(f"← HTTP {code}, {ms:.0f} мс")
        if obj is None:
            print(f"Ответ не JSON (HTTP {code}): {text[:300]}")
            return None
        st = obj.get("status")
        if st != 0:
            msg = f"Ошибка {st} ({CODES.get(st, 'неизвестный код')})"
            if obj.get("message"):
                msg += f": {obj['message']}"
            if obj.get("field"):
                msg += f" [поле {obj['field']}]"
            if obj.get("retry_after") is not None:
                msg += f", повторить через {obj['retry_after']} с"
            print(msg)
            if obj.get("displaced_at"):
                print(f"Токен отозван входом с другого устройства в {obj['displaced_at']}.")
            if st in (-2, -9):
                self.token = None
        return obj


# Эти поля всегда строки, даже если состоят из цифр: серийный номер 2100001, логин, телефон.
STRING_FIELDS = {"serial", "login", "name", "password", "old_password", "phone", "email", "battery",
                 "calibration_date", "last_maintenance", "device_uid", "reason", "session_token", "token"}


def parse_args(line):
    """`a=1 b="x y" {json}` → dict. Значение читается как JSON, если получается, иначе строка."""
    line = line.strip()
    if line.startswith("{"):
        return json.loads(line)
    out = {}
    for part in shlex.split(line, posix=True):
        if "=" not in part:
            raise ValueError(f"ожидалось ключ=значение, а не «{part}»")
        k, v = part.split("=", 1)
        if k in STRING_FIELDS:
            out[k] = v
            continue
        try:
            out[k] = json.loads(v)
        except ValueError:
            out[k] = v
    return out


def table(rows, cols):
    """cols: [(ключ, заголовок, функция-формат или None)]."""
    if not rows:
        print("(пусто)")
        return
    cells = []
    for r in rows:
        line = []
        for key, _, fmt in cols:
            v = r.get(key)
            v = fmt(v, r) if fmt else v
            line.append("—" if v is None or v == "" else str(v))
        cells.append(line)
    widths = [max(len(h), *(len(c[i]) for c in cells)) for i, (_, h, _) in enumerate(cols)]
    widths = [min(w, 40) for w in widths]
    print("  ".join(h.ljust(w) for (_, h, _), w in zip(cols, widths)))
    print("  ".join("-" * w for w in widths))
    for c in cells:
        print("  ".join(x[:w].ljust(w) for x, w in zip(c, widths)))
    print(f"Всего: {len(rows)}")


def dump(obj):
    print(json.dumps(obj, ensure_ascii=False, indent=2))


class Shell(cmd.Cmd):
    intro = "Консоль Guarder. help — список команд, exit — выход."

    def __init__(self, api):
        super().__init__()
        self.api = api
        self.raw_json = False
        self.update_prompt()

    def update_prompt(self):
        who = f"{self.user}@{self.api.client}" if self.api.token else "не вошли"
        self.prompt = f"guarder [{who}]> "

    user = None

    def onecmd(self, line):
        try:
            return super().onecmd(line)
        except (ValueError, json.JSONDecodeError) as e:
            print(f"Ошибка в аргументах: {e}")
        except urllib.error.URLError as e:
            print(f"Нет связи с сервером: {e.reason}")
        except (ConnectionError, TimeoutError, OSError) as e:
            print(f"Нет связи с сервером: {e}")
        except KeyboardInterrupt:
            print("\nПрервано.")

    def postcmd(self, stop, line):
        self.update_prompt()
        return stop

    def emptyline(self):
        pass

    def default(self, line):
        print(f"Неизвестная команда «{line.split()[0]}». help — список команд.")

    def show(self, r, cols=None, key="items"):
        if r is None or r.get("status") != 0:
            return
        if self.raw_json or cols is None:
            dump(r)
        else:
            table(r.get(key) or [], cols)
            if r.get("next_cursor") is not None:
                print(f"Есть ещё. Следующая страница: cursor={r['next_cursor']}")

    # ---------- общее
    def do_exit(self, _):
        """exit — выход."""
        return True

    do_quit = do_exit

    def do_EOF(self, _):
        print()
        return True

    def do_json(self, arg):
        """json on|off — показывать ответы целиком в JSON вместо таблиц."""
        self.raw_json = arg.strip() != "off"
        print("Ответы в JSON." if self.raw_json else "Ответы таблицами.")

    def do_verbose(self, arg):
        """verbose on|off — печатать каждый запрос и время ответа (токен и пароли скрыты)."""
        self.api.verbose = arg.strip() != "off"
        print("Подробный вывод включён." if self.api.verbose else "Подробный вывод выключен.")

    def do_status(self, _):
        """status — адрес сервера, пользователь, начало токена."""
        print(f"Сервер: {self.api.url}")
        if self.api.token:
            print(f"Вошли как {self.user}, клиент {self.api.client}, токен {self.api.token[:8]}…")
        else:
            print("Не вошли.")

    def do_token(self, arg):
        """token <64 hex> — использовать готовый токен (например, выданный другому клиенту)."""
        self.api.token = arg.strip() or None
        self.user, self.api.client = "?", "?"

    # ---------- вход
    def do_login(self, arg):
        """login <логин> [client=admin|android|web] [password=...] [device_uid=...] — вход. Без password спросит пароль."""
        parts = shlex.split(arg)
        if not parts:
            print("Укажите логин: login admin")
            return
        login, extra = parts[0], parse_args(" ".join(shlex.quote(p) for p in parts[1:]))
        client = extra.get("client", "admin")
        password = extra.get("password") or os.environ.get("GUARDER_PASSWORD") or getpass.getpass("Пароль: ")
        # Постоянный идентификатор этой консоли: повторный вход не выбивает сам себя (-9).
        device_uid = str(extra.get("device_uid") or f"guarder-cli-{socket.gethostname()}")[:64]
        r = self.api.call("user/login", {"login": login, "password": str(password), "client": client,
                                         "device_uid": device_uid}, auth=False)
        if r and r.get("status") == 0:
            self.api.token, self.api.client, self.user = r["token"], client, login
            u = r.get("user", {})
            print(f"Вход выполнен: {u.get('name')} ({ROLES.get(u.get('role'), u.get('role'))}), "
                  f"токен живёт {r.get('expires_in', 0) // 60} мин, время сервера {r.get('server_time')}")
            if r.get("settings"):
                print(f"Настройки: {json.dumps(r['settings'], ensure_ascii=False)}")

    def do_ping(self, _):
        """ping — проверить токен и продлить его."""
        t0 = time.perf_counter()
        r = self.api.call("user/ping")
        if r and r.get("status") == 0:
            if self.raw_json:
                dump(r)
            else:
                print(f"OK за {(time.perf_counter() - t0) * 1000:.0f} мс, время сервера {r.get('server_time')}")

    def do_logout(self, _):
        """logout — выйти и отозвать токен."""
        r = self.api.call("user/logout")
        if r and r.get("status") == 0:
            print("Вышли.")
        self.api.token = None

    # ---------- пользователи
    USER_COLS = [("id", "id", None), ("login", "логин", None), ("name", "имя", None),
                 ("role", "роль", lambda v, r: ROLES.get(v, v)),
                 ("is_active", "активен", lambda v, r: "да" if v else "нет"),
                 ("locked", "блок", lambda v, r: "да" if v else ""),
                 ("has_password", "пароль", lambda v, r: "есть" if v else "нет"),
                 ("phone", "телефон", None), ("email", "email", None)]

    def do_users(self, arg):
        """users — список пользователей (админ)."""
        self.show(self.api.call("user/list", parse_args(arg)), self.USER_COLS)

    def do_directory(self, arg):
        """directory — справочник имён (без телефонов и почты)."""
        self.show(self.api.call("user/directory", parse_args(arg)),
                  [("id", "id", None), ("name", "имя", None), ("role", "роль", lambda v, r: ROLES.get(v, v))])

    def do_user_add(self, arg):
        """user-add login=... name=... role=0|1|2|4 [phone=...] [email=...] [password=...] — новый пользователь."""
        body = parse_args(arg)
        if "password" not in body:
            body["password"] = getpass.getpass("Пароль нового пользователя: ")
        r = self.api.call("user/create", body)
        if r and r.get("status") == 0:
            print(f"Создан, id={r['user_id']}")

    def do_user_edit(self, arg):
        """user-edit user_id=N [name=] [role=] [is_active=true|false] [password=] [can_edit_threshold=true|false] — изменить пользователя (админ)."""
        r = self.api.call("user/edit", parse_args(arg))
        if r and r.get("status") == 0:
            print("Сохранено.")

    def do_passwd(self, _):
        """passwd — сменить свой пароль."""
        old = getpass.getpass("Текущий пароль: ")
        new = getpass.getpass("Новый пароль: ")
        if new != getpass.getpass("Ещё раз: "):
            print("Пароли не совпали.")
            return
        r = self.api.call("user/edit", {"old_password": old, "password": new})
        if r and r.get("status") == 0:
            print("Пароль изменён. Другие токены отозваны; этот, возможно, тоже — проверьте ping.")

    # ---------- приборы
    DEVICE_COLS = [("serial", "серийный", None), ("name", "название", None), ("device_type", "тип", None),
                   ("status", "статус", lambda v, r: DEVICE_STATUS.get(v, v)),
                   ("battery", "батарея", None), ("calibration_date", "калибровка", None),
                   ("active_session", "сессия", lambda v, r: f"#{v['session_id']} {v.get('user_name') or ''}".strip() if isinstance(v, dict) else None)]

    def do_devices(self, arg):
        """devices — список приборов."""
        self.show(self.api.call("device/list", parse_args(arg)), self.DEVICE_COLS)

    def do_device_add(self, arg):
        """device-add serial=... [name=] [device_type=N] [battery=] [battery_capacity=N] [calibration_date=ГГГГ-ММ-ДД] [last_maintenance=ГГГГ-ММ-ДД] [status=N]"""
        r = self.api.call("device/add", parse_args(arg))
        if r and r.get("status") == 0:
            print(f"Прибор добавлен{', id=' + str(r['device_id']) if 'device_id' in r else ''}.")

    def do_device_edit(self, arg):
        """device-edit serial=... [поля как в device-add] — изменить прибор. status=1|2 закрывает его активную сессию."""
        r = self.api.call("device/edit", parse_args(arg))
        if r and r.get("status") == 0:
            n = r.get("force_closed_sessions") or 0
            print("Сохранено." + (f" Принудительно закрыто сессий: {n}." if n else ""))

    # ---------- сессии
    def do_sessions(self, arg):
        """sessions [status=active|closed|force_closed] [limit=N] [cursor=N] — список сессий, новые сверху."""
        body = parse_args(arg)
        if isinstance(body.get("status"), str):
            body["status"] = body["status"].split(",")
        self.show(self.api.call("session/list", body),
                  [("session_id", "id", None), ("status", "статус", None), ("serial", "прибор", None),
                   ("user_name", "пользователь", None), ("start_time", "начало", None), ("end_time", "конец", None),
                   ("events", "событий", None), ("alarms", "тревог", None), ("max_der", "макс. МЭД", None),
                   ("closed_by", "закрыл", None)])

    # ---------- произвольный запрос
    def do_call(self, arg):
        """call <эндпоинт> [ключ=значение … | {JSON}] — любой запрос; токен добавляется сам. Пример: call session/list {"limit": 5}"""
        parts = arg.strip().split(None, 1)
        if not parts:
            print("Пример: call user/ping")
            return
        r = self.api.call(parts[0], parse_args(parts[1]) if len(parts) > 1 else {})
        if r is not None:
            dump(r)

    # ---------- нагрузка
    def do_load(self, arg):
        """load [threads=20] [seconds=10] [endpoint=user/ping] [body={...}] — нагрузочный тест текущим токеном."""
        a = parse_args(arg)
        threads, seconds = int(a.get("threads", 20)), float(a.get("seconds", 10))
        endpoint, body = a.get("endpoint", "user/ping"), dict(a.get("body") or {})
        if self.api.token and "token" not in body:
            body["token"] = self.api.token
        if endpoint == "user/ping" and "token" not in body:
            print("Сначала войдите (login): без токена сервер на каждый запрос ответит -2.")
            return
        # Проверка одним запросом: если связи нет, нагрузку не запускаем.
        self.api.raw(endpoint, body)
        print(f"{threads} потоков, {seconds:.0f} с, {endpoint} … (Ctrl+C — остановить)")
        lat, codes, lock = [], {}, threading.Lock()
        stop_at = time.perf_counter() + seconds
        stop = threading.Event()

        def worker():
            while not stop.is_set() and time.perf_counter() < stop_at:
                try:
                    http, obj, ms, _ = self.api.raw(endpoint, body)
                    key = obj.get("status") if obj else f"HTTP {http}"
                except Exception as e:  # noqa: BLE001 — считаем любую сетевую ошибку
                    reason = getattr(e, "reason", None) or e
                    key, ms = f"{type(e).__name__}: {str(reason)[:80]}", None
                with lock:
                    codes[key] = codes.get(key, 0) + 1
                    if ms is not None:
                        lat.append(ms)

        t0 = time.perf_counter()
        with ThreadPoolExecutor(threads) as ex:
            futs = [ex.submit(worker) for _ in range(threads)]
            try:
                for f in futs:
                    f.result()
            except KeyboardInterrupt:
                stop.set()
                print("\nОстановлено.")
        el = time.perf_counter() - t0
        total = sum(codes.values())
        print(f"Запросов: {total} за {el:.1f} с — {total / el:.0f} в секунду")
        for k, n in sorted(codes.items(), key=lambda x: -x[1]):
            name = CODES.get(k, "") if isinstance(k, int) else ""
            print(f"  {k} {name}: {n}")
        if lat:
            lat.sort()
            q = lambda p: lat[min(len(lat) - 1, int(len(lat) * p))]
            print(f"Время ответа, мс: медиана {statistics.median(lat):.0f}, 95% {q(0.95):.0f}, "
                  f"99% {q(0.99):.0f}, максимум {lat[-1]:.0f}")

    # имена команд с дефисом
    def get_names(self):
        return [n for n in dir(self.__class__)]

    def completenames(self, text, *ignored):
        return [n[3:].replace("_", "-") for n in self.get_names()
                if n.startswith("do_") and n[3:].replace("_", "-").startswith(text) and n != "do_EOF"]

    def parseline(self, line):
        c, arg, line = super().parseline(line)
        return (c.replace("-", "_") if c else c), arg, line

    identchars = cmd.Cmd.identchars + "-"

    def do_help(self, arg):
        """help [команда] — справка."""
        if arg:
            fn = getattr(self, "do_" + arg.replace("-", "_"), None)
            print((fn.__doc__ or "Нет справки.") if fn else f"Нет команды «{arg}».")
            return
        groups = [("Вход", ["login", "ping", "logout", "passwd", "token", "status"]),
                  ("Пользователи", ["users", "directory", "user-add", "user-edit"]),
                  ("Приборы и сессии", ["devices", "device-add", "device-edit", "sessions"]),
                  ("Прочее", ["call", "load", "json", "verbose", "exit"])]
        for title, names in groups:
            print(f"\n{title}:")
            for n in names:
                doc = (getattr(self, "do_" + n.replace("-", "_")).__doc__ or "").split("\n")[0]
                print(f"  {doc}")
        print("\nЗначения: ключ=значение; строки с пробелами в кавычках; true/false/числа/[списки] читаются как JSON.")


def make_ssl(args):
    if args.insecure:
        ctx = ssl.create_default_context()
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE
        return ctx
    return ssl.create_default_context(cafile=args.ca) if args.ca else ssl.create_default_context()


def main():
    p = argparse.ArgumentParser(description="Консоль для проверки сервера Guarder")
    p.add_argument("--url", default=os.environ.get("GUARDER_URL", "https://127.0.0.1:8443"),
                   help="адрес сервера (или переменная GUARDER_URL)")
    p.add_argument("--ca", help="файл сертификата сервера (.pem), если он самоподписанный")
    p.add_argument("--insecure", action="store_true", help="не проверять сертификат (только для отладки)")
    p.add_argument("--timeout", type=float, default=15, help="таймаут запроса, с")
    p.add_argument("--proxy", help="ходить через этот прокси, например http://proxy:3128 (по умолчанию напрямую)")
    p.add_argument("-c", "--command", action="append", default=[],
                   help="выполнить команду и выйти; можно несколько раз. Пароль — из GUARDER_PASSWORD")
    args = p.parse_args()

    if args.insecure:
        print("Внимание: сертификат сервера не проверяется.")
    shell = Shell(Api(args.url, make_ssl(args), args.timeout, args.proxy))
    if args.command:
        for c in args.command:
            print(f"> {c}")
            shell.onecmd(c)
            shell.postcmd(False, c)
        return
    try:
        shell.cmdloop()
    except KeyboardInterrupt:
        print()


if __name__ == "__main__":
    main()
