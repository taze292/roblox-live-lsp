from pathlib import Path
from tempfile import TemporaryDirectory

from mergeEnvironmentTypes import BEGIN_MARKER, merge_types


with TemporaryDirectory() as directory:
    target = Path(directory) / "types.d.luau"
    target.write_text("declare game: any\ndeclare debug: {\n    info: () -> string,\n}\n")
    executor = "declare function hookfunction(): ()\ndeclare debug: { getconstant: () -> any }\ndeclare function getrenv(): RobloxEnvironment"
    merge_types(target, executor, target)
    merged = target.read_text()
    environment = merged.split("type RobloxEnvironment = {", 1)[1].split("}\n", 1)[0]
    assert "game: any" in environment
    assert "debug: RobloxRuntimeDebug" in environment
    assert "type RobloxRuntimeDebug = {\n    info: () -> string," in merged
    assert "print: any" in environment
    assert "pairs: any" in environment
    assert "hookfunction" not in environment
    assert "integer:" not in environment
    assert merged.index("debug: RobloxRuntimeDebug") < merged.index("declare debug: { getconstant")
    merge_types(target, executor, target)
    assert target.read_text() == merged
    assert merged.count(BEGIN_MARKER) == 1
print("Environment definition merge passed")
