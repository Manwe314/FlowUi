"""Freeze one verified frame campaign and the code used to replay it."""

from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import shutil
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

from Analyzer.report import collect, report
from .build import store_json
from .catalog import ROOT, decode, file_hash, require


def _files(root, folders=None):
    for path in sorted(root.iterdir()):
        relative = path.relative_to(root)
        if path.name.startswith(".") or path.name == "__pycache__":
            continue
        require(not path.is_symlink(), "linked files cannot be archived")
        if path.is_dir() and (folders is None or path.name in folders):
            for entry, child in _files(path):
                yield entry, relative / child
        if path.is_file():
            yield path, relative


def archive(run: Path, output: Path, plots: bool) -> int:
    """Create a checksummed offline bundle. Approval is always a separate human decision."""
    data = collect(run)
    plan = data["plan"]
    require(
        data["levels"] and all(row["status"] == "complete" for row in data["levels"]),
        "archive requires a complete frame campaign",
    )
    require(not output.is_relative_to(run), "choose an archive location outside the campaign")
    source = (plan.get("build") or {}).get("source", {})
    output.mkdir(parents=True, exist_ok=False)
    with TemporaryDirectory(dir=output) as temporary:
        staging = Path(temporary)
        saved = staging / "campaign"
        for path, relative in _files(run):
            target = saved / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, target)
        require(file_hash(saved / "plan.json") == data["planHash"], "campaign changed")
        # Replay the snapshot. The original measurements and reports stay untouched.
        previous = set((saved / "analysis").glob("*"))
        with redirect_stdout(StringIO()):
            require(report(saved, plots=plots) == 0, "archive replay failed")
        (latest,) = set((saved / "analysis").glob("*")) - previous
        summary = decode((latest / "summary.json").read_bytes())
        bundle = staging / "campaign.zip"
        with ZipFile(bundle, "x", compression=ZIP_DEFLATED, compresslevel=3) as handle:
            for path, relative in _files(saved):
                handle.write(path, "campaign/" + relative.as_posix())
            folders = {
                "Analyzer",
                "Diagnostics",
                "Profiles",
                "Protocols",
                "Workloads",
                "cmake",
                "include",
                "python",
                "src",
                "tests",
            }
            for path, relative in _files(ROOT, folders):
                if relative.suffix in (
                    ".py",
                    ".json",
                    ".txt",
                    ".lock",
                    ".in",
                    ".hpp",
                    ".cpp",
                    ".cmake",
                    ".md",
                ) and not path.is_relative_to(output):
                    handle.write(path, "Benchmark/" + relative.as_posix())
        with ZipFile(bundle) as handle:
            require(handle.testzip() is None, "corrupt archive")
        digest = file_hash(bundle)
        bundle.rename(output / bundle.name)
    receipt = {
        "schemaVersion": 1,
        "archiveHash": digest,
        "planHash": data["planHash"],
        "analyzerHash": summary["analyzerHash"],
        "revision": source.get("revision"),
        "sourceClean": source.get("dirty") is False,
        "approved": False,
        "report": (latest / "index.html").relative_to(staging).as_posix(),
    }
    (output / "SHA256SUMS").write_text(f"{digest}  campaign.zip\n", encoding="ascii")
    store_json(output / "receipt.json", receipt)
    print(f"Archived {output / 'campaign.zip'} · SHA-256 {digest}")
    return 0
