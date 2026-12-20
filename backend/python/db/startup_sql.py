"""Offline MySQL DDL for ems-daemon. Each statement creates one complete table."""

from pathlib import Path
import re

import sqlalchemy as sa
from sqlalchemy.dialects import mysql
from sqlalchemy.schema import CreateIndex, CreateTable

from .targets import target_metadata


def _create_table(table: sa.Table) -> str:
    dialect = mysql.dialect()
    sql = str(CreateTable(table, if_not_exists=True).compile(dialect=dialect)).strip()
    if not re.fullmatch(r"[a-z][a-z0-9_]*", table.name) or not sql.startswith(
        f"CREATE TABLE IF NOT EXISTS {table.name} ("
    ):
        raise ValueError(f"Unsupported startup table name: {table.name}")

    # Inline MySQL indexes so a failed launch can never leave a partly indexed table.
    body, end, options = sql.rpartition("\n)")
    if not end or any(fk.use_alter for fk in table.foreign_key_constraints):
        raise ValueError(f"Expected self-contained MySQL DDL for {table.name}")
    for index in sorted(table.indexes, key=lambda item: item.name):
        ddl = str(CreateIndex(index).compile(dialect=dialect))
        head, on, expressions = ddl.partition(f" ON {table.name} ")
        if not on or not head.startswith(("CREATE INDEX ", "CREATE UNIQUE INDEX ")):
            raise ValueError(f"Unsupported MySQL index: {index.name}")
        body += f",\n\t{head.removeprefix('CREATE ')} {expressions}"
    # Some SQLAlchemy releases iterate table options through a set. Keep package bytes stable.
    parts = re.findall(r"[A-Z_]+=(?:'(?:''|[^'])*'|\S+)", options)
    if " ".join(parts) != options:
        raise ValueError(f"Unsupported MySQL table options for {table.name}")
    parts.sort(key=lambda part: (not part.startswith("ENGINE="), part))
    sql = body + end + " ".join(parts)
    statement = "\n".join(line.rstrip() for line in sql.splitlines())
    if ";\n" in statement:
        raise ValueError(f"Reserved statement delimiter in {table.name}")
    return statement + ";\n"


def export_sql(directory: Path, database: str | None = None) -> None:
    """Emit both schemas by default, without opening a database or exporting any records."""
    directory.mkdir(parents=True, exist_ok=True)
    for name in (database,) if database else ("ems", "ems_web"):
        tables = target_metadata(name).sorted_tables
        content = "".join(_create_table(table) for table in tables)
        (directory / f"{name}.sql").write_text(content, encoding="utf-8", newline="\n")
