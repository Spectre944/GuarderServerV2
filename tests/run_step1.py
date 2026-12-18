"""Run the integration suite against a disposable local database and server."""
import argparse
import getpass
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--mysql", default="mysql")
    parser.add_argument("--exe", type=Path, default=ROOT / "x64/Debug/gusard.exe")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    password = os.environ.pop("MYSQL_PWD", None) or getpass.getpass("Local MySQL root password: ")
    db = "guardtest" + secrets.token_hex(6)
    pw = secrets.token_hex(16)
    mysql = [args.mysql, "--no-defaults", "-h127.0.0.1", "-P3306", "-uroot", "--default-character-set=utf8mb4"]

    def root(sql):
        subprocess.run(mysql, input=sql.encode(), check=True, env=dict(os.environ, MYSQL_PWD=password))

    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder)
        with socket.socket() as sock:
            sock.bind(("127.0.0.1", 0))
            port = sock.getsockname()[1]
        cfg = json.loads((ROOT / "config.example.json").read_text(encoding="utf-8-sig"))
        cfg.update(device_utc_offset_minutes=120, ports=f"127.0.0.1:{port}", web_root=folder, db_pool_size=4,
                   app_log_file=str(path / "server.log"), error_log_file=str(path / "http.log"),
                   dsn=f"DRIVER={{MySQL ODBC 8.0 ANSI Driver}};SERVER=127.0.0.1;PORT=3306;DATABASE={db};UID={db};PWD={pw};CHARSET=utf8mb4")
        (path / "config.json").write_text(json.dumps(cfg), encoding="utf8")
        root(f"CREATE DATABASE {db} CHARACTER SET utf8mb4;")
        try:
            root(f"USE {db};\n" + (ROOT / "db/001_schema.sql").read_text(encoding="utf-8-sig"))
            root(f"USE {db};\n" + (ROOT / "db/002_events.sql").read_text(encoding="utf-8-sig"))
            root(f"USE {db};\n" + (ROOT / "db/003_measurements.sql").read_text(encoding="utf-8-sig"))
            root(f"CREATE USER '{db}'@'localhost' IDENTIFIED BY '{pw}';")
            try:
                root(f"GRANT SELECT,INSERT,UPDATE,DELETE ON {db}.* TO '{db}'@'localhost';")
                subprocess.run([exe, "--set-password", "admin"], cwd=folder,
                               input=b"AdminPass123\nAdminPass123\n", check=True)
                for phase in ("suite", "restart"):
                    proc = subprocess.Popen([exe], cwd=folder)
                    try:
                        for _ in range(100):
                            if proc.poll() is not None:
                                raise RuntimeError("Test server exited")
                            try:
                                with socket.create_connection(("127.0.0.1", port), timeout=.2):
                                    break
                            except OSError:
                                time.sleep(.1)
                        else:
                            raise TimeoutError("Test server startup")
                        subprocess.run([sys.executable, ROOT / "tests/test_step1.py"], check=True,
                                       env=dict(os.environ, GUARD_TEST_DB=db, GUARD_PHASE=phase,
                                            GUARD_TOKENS=str(path / "tokens.json"), GUARD_TEST_PORT=str(port),
                                                GUARD_MYSQL=args.mysql, MYSQL_PWD=pw))
                    finally:
                        proc.terminate()
                        proc.wait()
            finally:
                root(f"DROP USER '{db}'@'localhost';")
        finally:
            root(f"DROP DATABASE {db};")


if __name__ == "__main__":
    main()
