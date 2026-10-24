"""Exercise persistence across two independent firmware host processes."""
import pathlib
import subprocess
import tempfile

binary = pathlib.Path(__file__).resolve().parent / "checkpoint_restart"
with tempfile.TemporaryDirectory(prefix="nebula-checkpoint-") as directory:
    image = pathlib.Path(directory) / "node1.bin"
    subprocess.run([str(binary), "save", str(image)], check=True)
    assert image.stat().st_size == 256
    subprocess.run([str(binary), "resume", str(image)], check=True)
    assert list(image.parent.iterdir()) == [image]
print("PASS separate-process persistence and atomic temporary-file cleanup")
