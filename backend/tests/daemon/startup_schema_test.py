"""Check the startup gate without a database server or any deployment credentials."""

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def run(daemon: Path, sql: Path):
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as folder:
        root = Path(folder)
        conf = root / "conf"
        conf.mkdir()
        (conf / "log.json").write_text('{"modules": {}}')
        config = conf / "proc_manage.json"
        process = {"name": "schema_probe", "cmd": sys.executable, "args": ["-c", "pass"]}
        document = {"databaseConfig": "conf/db.json", "processes": [process]}
        config.write_text(json.dumps(document))
        env = {k: v for k, v in os.environ.items() if not k.startswith("EMS_")}
        env["EMS_ROOT"] = str(root)

        def invoke(expected, *args):
            result = subprocess.run([daemon, *args], env=env, capture_output=True, timeout=5)
            assert result.returncode == expected, (result.stdout, result.stderr)
            assert b"credential-marker" not in result.stdout + result.stderr
            return result.stderr

        invoke(0, "--check-config")
        assert b"conf/db.json" in invoke(1)
        db = {"user": "test", "password": "credential-marker", "database": "ems"}
        (conf / "db.json").write_text(json.dumps(db))
        assert b"ems.sql" in invoke(1)
        scripts = root / "data/mysql"
        shutil.copytree(sql, scripts)
        (scripts / "ems_web.sql").write_text("DROP TABLE auth_user;\n")
        assert b"ems_web.sql" in invoke(1)
        document["databaseConfig"] = ""
        config.write_text(json.dumps(document))
        assert b"databaseConfig" in invoke(1, "--check-config")


if __name__ == "__main__":
    run(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
