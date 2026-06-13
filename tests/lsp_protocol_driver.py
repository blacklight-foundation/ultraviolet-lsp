#!/usr/bin/env python3
from pathlib import Path
import sys

PARTS = [
    "session.py",
    "initialization.py",
    "fixtures.py",
    "documents.py",
    "features_navigation.py",
    "features_modules_completion.py",
    "features_semantics_editing.py",
    "formatting_and_actions.py",
    "lifecycle.py",
    "workspace_operations.py",
    "primary_document_flow.py",
    "main.py",
]


def load_driver_parts():
    parts_root = Path(__file__).with_name("lsp_protocol")
    for part_name in PARTS:
        part_path = parts_root / part_name
        source = part_path.read_text(encoding="utf-8")
        exec(compile(source, str(part_path), "exec"), globals())


load_driver_parts()


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
