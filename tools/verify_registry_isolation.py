"""Chứng minh registry project của VXPEngine không nhận entry của nền tảng khác.

VQEAFEngine là một nền tảng riêng (QEAPP), dùng chung vỏ UI với VXPEngine. Bản
build cũ của nó ghi vào %APPDATA%\\VXPEngine\\..., nên đã có lần một project
QEAPP nằm trong registry của VXPEngine. Script này dựng một registry tổng hợp có
lẫn entry QEAPP với đường dẫn **còn tồn tại** (để không bị loại vì lý do khác) rồi
khẳng định nó bị loại vì đúng lý do nền tảng.

Chạy:  ./.venv/Scripts/python.exe tools/verify_registry_isolation.py
Thoát 0 = đạt, 1 = hỏng.
"""
from __future__ import annotations

import json
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "app"))

from project_store import ProjectStore  # noqa: E402


def entry(name: str, path: Path, **extra) -> dict:
    """Một entry registry tối thiểu, đủ trường bắt buộc của ProjectInfo."""
    data = {
        "name": name,
        "path": str(path),
        "created_at": "2026-01-01T00:00:00+00:00",
        "modified_at": "2026-01-01T00:00:00+00:00",
        "app_name": name.lower(),
        "app_id": "1234567",
        "package_name": f"com.vxp.{name.lower()}",
    }
    data.update(extra)
    return data


def main() -> int:
    failures = []

    # AppDataLocation phụ thuộc tên ứng dụng, nên phải đặt đúng danh tính IDE
    # trước khi ProjectStore() đọc QStandardPaths — nếu không sẽ kiểm tra nhầm
    # thư mục của script.
    try:
        from PySide6.QtCore import QCoreApplication

        if QCoreApplication.instance() is None:
            QCoreApplication.setApplicationName("VXPEngine")
            QCoreApplication.setOrganizationName("VXPEngine")
            QCoreApplication([])
    except Exception as exc:  # pragma: no cover - chỉ để báo rõ lý do
        print(f"không dựng được QCoreApplication: {type(exc).__name__}: {exc}")

    with tempfile.TemporaryDirectory(prefix="vxpe-registry-") as tmp:
        base = Path(tmp)
        vxp_a, vxp_b, qeapp = base / "Alpha", base / "Beta", base / "KiemTra"
        for d in (vxp_a, vxp_b, qeapp):
            d.mkdir()

        registry = base / "projects.json"
        registry.write_text(
            json.dumps(
                [
                    entry("Alpha", vxp_a),
                    entry(
                        "Kiem Tra",
                        qeapp,
                        kind="qeapp",
                        framework="VQEAF SDK",
                        platform="QEAPP (native ABI v2)",
                        package_name="org.vqeaf.kiem_tra",
                    ),
                    entry("Beta", vxp_b),
                ],
                indent=2,
            ),
            encoding="utf-8",
        )

        store = ProjectStore()
        store.data_dir = base
        store.registry_path = registry
        loaded = store.load()
        names = [p.name for p in loaded]

        print(f"registry tổng hợp : {len(names)} entry nạp được -> {names}")
        if "Kiem Tra" in names:
            failures.append("entry QEAPP lọt vào danh sách project của VXPEngine")
        if names != ["Alpha", "Beta"]:
            failures.append(f"entry VXP bị ảnh hưởng: {names}")

        # Entry QEAPP không có 'kind' nhưng có framework của nền tảng kia cũng phải bị loại.
        registry.write_text(
            json.dumps([entry("Beta", vxp_b), entry("La", qeapp, framework="VQEAF QEAPP")]),
            encoding="utf-8",
        )
        names = [p.name for p in store.load()]
        print(f"framework lạ      : {names}")
        if names != ["Beta"]:
            failures.append(f"entry chỉ có framework VQEAF không bị loại: {names}")

    # Registry thật: chỉ ĐỌC file, không gọi load() — load() có thể ghi lại
    # registry hoặc dọn signing trong project của người dùng, và một script kiểm
    # tra không được phép sửa dữ liệu thật.
    real = ProjectStore()
    if real.registry_path.exists():
        raw = json.loads(real.registry_path.read_text(encoding="utf-8"))
        items = [it for it in (raw if isinstance(raw, list) else []) if isinstance(it, dict)]
        foreign = [
            it.get("name")
            for it in items
            if str(it.get("kind") or "").strip().lower() in {"qeapp", "qen"}
            or "VQEAF" in str(it.get("framework") or "").upper()
        ]
        print(f"registry thật     : {len(items)} entry trong file, "
              f"{len(foreign)} entry nền tảng khác {foreign or ''}".rstrip())
        if foreign:
            print("  (bị guard loại khi nạp — không hiện trong danh sách project)")
    else:
        print("registry thật     : chưa có (bỏ qua)")

    if failures:
        for f in failures:
            print(f"FAIL: {f}")
        return 1
    print("PASS: registry chỉ chứa project của VXPEngine")
    return 0


if __name__ == "__main__":
    sys.exit(main())
