def write_workspace(root):
    source_root = root / "Source"
    source_root.mkdir()
    math_root = source_root / "Math"
    math_root.mkdir()
    manifest = "\n".join(
        [
            "[[assembly]]",
            'name = "LspProtocolFixture"',
            'kind = "library"',
            'root = "Source"',
            "",
            "[build]",
            "incremental = false",
            "progress = false",
            "",
            "[toolchain]",
            'target_profile = "x86_64-win64"',
            "",
        ]
    )
    source = "\n".join(
        [
            "//! LSP protocol fixture.",
            "",
            "using Math::multiply",
            "using Math::{divide}",
            "",
            "/// Adds two fixture values.",
            "public procedure add(left: i32, right: i32) -> i32 {",
            "    return left + right",
            "}",
            "",
            "public procedure useAdd() -> i32 {",
            "    let result: i32 = add(1, 2)",
            "    return result",
            "}",
            "",
            "public procedure useUnicodePrefix() -> i32 {",
            "    let café: i32 = add(1, 2)",
            "    return café",
            "}",
            "",
            "internal record NumberBox {",
            "    internal value: i32",
            "}",
            "",
            "internal class ServiceBase {}",
            "internal class DerivedService <: ServiceBase {}",
            "",
            "internal procedure makeBox() -> NumberBox {",
            "    return NumberBox { value: add(1, 2) }",
            "}",
            "",
            "public procedure useBox() -> NumberBox {",
            "    let box: NumberBox = makeBox()",
            "    return box",
            "}",
            "",
        ]
    )
    fixit_source = "\n".join(
        [
            "//! LSP protocol fixture.",
            "",
            "pub procedure add(left: i32, right: i32) -> i32 {",
            "    return left + right",
            "}",
            "",
        ]
    )
    (root / "Ultraviolet.toml").write_text(manifest, encoding="utf-8")
    source_path = source_root / "Main.uv"
    source_path.write_text(source, encoding="utf-8")
    math_source = "\n".join(
        [
            "//! Math fixture module.",
            "",
            "public procedure multiply(left: i32, right: i32) -> i32 {",
            "    return left * right",
            "}",
            "",
            "public procedure divide(left: i32, right: i32) -> i32 {",
            "    return left / right",
            "}",
            "",
        ]
    )
    math_path = math_root / "Main.uv"
    math_path.write_text(math_source, encoding="utf-8")
    return source_path, source, fixit_source, math_path


def write_extra_workspace(root):
    source_root = root / "Source"
    source_root.mkdir(parents=True)
    manifest = "\n".join(
        [
            "[[assembly]]",
            'name = "LspExtraFixture"',
            'kind = "library"',
            'root = "Source"',
            "",
            "[build]",
            "incremental = false",
            "progress = false",
            "",
            "[toolchain]",
            'target_profile = "x86_64-win64"',
            "",
        ]
    )
    source = "\n".join(
        [
            "//! Extra LSP workspace fixture.",
            "",
            "public procedure extraValue() -> i32 {",
            "    return 7",
            "}",
            "",
        ]
    )
    (root / "Ultraviolet.toml").write_text(manifest, encoding="utf-8")
    source_path = source_root / "Main.uv"
    source_path.write_text(source, encoding="utf-8")
    return source_path


def write_duplicate_workspace(root):
    source_root = root / "Source"
    source_root.mkdir(parents=True)
    manifest = "\n".join(
        [
            "[[assembly]]",
            'name = "LspProtocolFixture"',
            'kind = "library"',
            'root = "Source"',
            "",
            "[build]",
            "incremental = false",
            "progress = false",
            "",
            "[toolchain]",
            'target_profile = "x86_64-win64"',
            "",
        ]
    )
    source = "\n".join(
        [
            "//! Duplicate LSP workspace fixture.",
            "",
            "public procedure add(left: i32, right: i32) -> i32 {",
            "    return left - right",
            "}",
            "",
        ]
    )
    (root / "Ultraviolet.toml").write_text(manifest, encoding="utf-8")
    source_path = source_root / "Main.uv"
    source_path.write_text(source, encoding="utf-8")
    return source_path


def procedure_source(name):
    return "\n".join(
        [
            "//! File operation fixture.",
            "",
            f"public procedure {name}() -> i32 {{",
            "    return 1",
            "}",
            "",
        ]
    )

