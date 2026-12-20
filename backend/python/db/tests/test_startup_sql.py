from pathlib import Path

from db.cli import main
from db.targets import target_metadata


def test_export_matches_packaged_mysql_ddl(tmp_path, monkeypatch):
    monkeypatch.setenv("EMS_DATABASE_URL", "invalid-url-export-must-be-offline")
    assert main(["export-sql", "--output-dir", str(tmp_path)]) == 0
    packaged = Path(__file__).resolve().parents[3] / "data" / "mysql"
    for database in ("ems", "ems_web"):
        file = tmp_path / f"{database}.sql"
        assert file.read_bytes() == (packaged / file.name).read_bytes()
        sql = file.read_text(encoding="utf-8")
        assert sql.endswith(";\n")
        statements = sql.split(";\n")[:-1]
        tables = target_metadata(database).sorted_tables
        for table, ddl in zip(tables, statements, strict=True):
            assert ddl.startswith(f"CREATE TABLE IF NOT EXISTS {table.name} (")
            assert ";" not in ddl
            for index in table.indexes:
                keyword = "UNIQUE INDEX" if index.unique else "INDEX"
                assert f"\n\t{keyword} {index.name} (" in ddl
            for fk in table.foreign_key_constraints:
                assert f"REFERENCES {fk.referred_table.name} (" in ddl


def test_export_web_only(tmp_path):
    assert main(["--database", "ems_web", "export-sql", "--output-dir", str(tmp_path)]) == 0
    assert not (tmp_path / "ems.sql").exists()
    sql = (tmp_path / "ems_web.sql").read_text(encoding="utf-8")
    assert "CREATE TABLE IF NOT EXISTS wiring_diagram (" in sql
    assert "INDEX ix_wiring_updated (" in sql
