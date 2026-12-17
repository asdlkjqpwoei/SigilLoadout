# /// script
# requires-python = ">=3.11"
# dependencies = ["ast-grep-py==0.51.4", "PyYAML==6.0.5"]
# ///
"""Run the repository's own CMake presets. Only Audit and Package use scratch copies."""
import argparse
import datetime
import hashlib
import json
import os
import re
import shutil
import subprocess
import stat
import sys
import tempfile
import time
import uuid
import xml.etree.ElementTree as Xml
import zipfile
from pathlib import Path

try:
    import yaml
    from CppStyle import InspectSources
except ImportError as Error:
    raise SystemExit(f"Missing dependency ({Error}). Use uv or install the pinned dependencies in Tools/Pipeline.py.")

Root = Path(__file__).resolve().parents[1]
Profile = yaml.safe_load((Root / "Tools/Pipeline.yaml").read_text(encoding="utf-8"))
Presets = json.loads((Root / "CMakePresets.json").read_text(encoding="utf-8"))
RunId = datetime.datetime.now().strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8]
Report = Root / ".pipeline" / RunId
Summary = {"project": Profile["Name"], "run": RunId, "status": "Running", "steps": [], "tests": {}}

def Require(Condition, Message):
    if not Condition:
        raise RuntimeError(Message)

def Save(PathName, Data):
    Text = json.dumps(Data, indent=2, ensure_ascii=False) + "\n"
    PathName.write_text(Text, encoding="utf-8", newline="\r\n")

def Digest(PathName):
    with PathName.open("rb") as Stream:
        return hashlib.file_digest(Stream, "sha256").hexdigest()

def Execute(Directory, Name, Arguments, Capture=False):
    Log = Report / (Name + ".log")
    Started = time.monotonic()
    Args = [str(Item) for Item in Arguments]
    print(">", Name, flush=True)
    Record = {"name": Name, "command": Args, "log": Log.name}
    Summary["steps"].append(Record)
    Save(Report / "Summary.json", Summary)

    with Log.open("wb") as Output:
        Result = subprocess.run(Args, cwd=Directory, stdout=Output, stderr=subprocess.STDOUT)

    Record.update(code=Result.returncode, seconds=round(time.monotonic() - Started, 2))
    Save(Report / "Summary.json", Summary)

    if Result.returncode:
        print(Log.read_bytes()[-2600:].decode("utf-8", "replace"))
        raise RuntimeError(f"{Name} failed ({Result.returncode}). See {Log}")

    if Capture:
        return Log.read_text(encoding="utf-8-sig", errors="replace").strip()

def Inputs():
    Ignored = {"build", "bin", "binaries", "out", ".pipeline", ".git", ".vs", "docs", ".idea", ".vscode",
               "__pycache__", "node_modules", "vcpkg_installed", ".venv", "cache", ".cache"}
    Private = {"notice.md", "cmakeuserpresets.json", "settings.yaml", "script.pkg", "defaults.yaml"}

    if (Root / ".git").exists():
        Data = subprocess.check_output(["git", "--no-optional-locks", "ls-files", "-z", "--cached", "--others",
                                        "--exclude-standard"], cwd=Root)
        Paths = [Path(Name) for Name in Data.decode("utf-8").split("\0") if Name]
    else:
        Paths = []

        for Base, Directories, Files in os.walk(Root):
            Directories[:] = [Entry for Entry in Directories if Entry.lower() not in Ignored]
            Paths.extend((Path(Base) / Item).relative_to(Root) for Item in Files)

    Result = []

    for Relative in sorted(set(Paths)):
        PathName = Root / Relative

        if Relative.parts[0].lower() in Ignored or Relative.as_posix().lower() in Private:
            continue

        if Relative.suffix.lower() in {".ohcache", ".ohvehicles", ".pkg", ".pyc"} or not PathName.is_file():
            continue

        Require(not PathName.is_symlink() and PathName.resolve().is_relative_to(Root), f"External file {Relative}")
        Result.append(Relative)

    return Result

def BinaryDirectory(Directory):
    Config = next(Item for Item in Presets["configurePresets"] if Item["name"] == Profile["ConfigurePreset"])
    Binary = Path(Config["binaryDir"].replace("$" + "{sourceDir}", str(Directory))).resolve()
    Require(Binary.is_relative_to(Directory.resolve()) and Binary != Directory, "Unexpected build directory")
    return Binary

def Doctor():
    Requirements = ["cmake", "ctest", "git", "cpack"]

    if Profile.get("RequiresNodeForFullVerification") or Profile.get("ExtraTests"):
        Requirements.append("node")

    if Profile.get("RequiresDotnet"):
        Requirements.append("dotnet")

    Versions = {}

    for Command in Requirements:
        if not shutil.which(Command):
            raise FileNotFoundError(f"Missing {Command}")

        Versions[Command] = Execute(Root, "Tool-" + Command, [Command, "--version"], True).splitlines()[0]

    Require(tuple(map(int, re.findall(r"\d+", Versions["cmake"])[:2])) >= (4, 2), "CMake 4.2+ required")

    for Suite in Profile.get("ExtraTests", []):
        Actual = tuple(map(int, re.findall(r"\d+", Versions[Suite["Program"]])[:3]))
        Required = tuple(map(int, Suite["MinimumVersion"].split(".")))
        Require(Actual >= Required, f"{Suite['Program']} {Suite['MinimumVersion']}+ required")

    Where = shutil.which("vswhere") or Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    Found = Execute(Root, "VisualStudio", [Where, "-latest", "-products", "*", "-version", "[18.0,19.0)",
                    "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-format", "json", "-utf8"], True)
    Instances = json.loads(Found)
    Require(Instances, "Install Visual Studio 2026 with MSVC x64")
    Vs = Path(Instances[0]["installationPath"])
    Versions["VisualStudio"] = Instances[0]["installationVersion"]
    Versions["MSVC"] = [Path(Item).name for Item in (Vs / "VC/Tools/MSVC").glob("*") if (Item / "bin/Hostx64/x64/cl.exe").exists()]
    Require(Versions["MSVC"], "MSVC x64 not found")
    import winreg

    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows Kits\Installed Roots") as Key:
        Kit = Path(winreg.QueryValueEx(Key, "KitsRoot10")[0])

    Versions["SDK"] = [Item.name for Item in (Kit / "Include").glob("*") if (Item / "um/Windows.h").exists()]
    Require(Versions["SDK"], "Windows SDK not found")
    Llvm = Vs / "VC/Tools/Llvm/x64/bin"

    for Tool in ("clang-format", "clang-tidy"):
        Program = Llvm / (Tool + ".exe")

        if not Program.exists():
            Program = shutil.which(Tool)

        if not Program:
            raise FileNotFoundError(f"Missing {Tool}. Install the VS LLVM tools.")

        Versions[Tool] = Execute(Root, "Tool-" + Tool, [Program, "--version"], True).splitlines()[0]

        if Tool == "clang-format":
            Formatter = Program
        else:
            Execute(Root, "TidyConfiguration", [Program, "--verify-config"])

    if (Root / "vcpkg.json").exists():
        Versions["vcpkg"] = bool(shutil.which("vcpkg") or os.environ.get("VCPKG_ROOT") or os.environ.get("CMAKE_TOOLCHAIN_FILE"))

    Execute(Root, "Presets", ["cmake", "--list-presets=all"])
    Summary["versions"] = Versions
    Require(Profile["SchemaVersion"] == 1 and set(Profile["Configurations"]) == {"Debug", "Release"}, "Invalid profile")
    return Formatter

def Verify(Directory, Config):
    Plan = Profile["Configurations"][Config]
    Binary = BinaryDirectory(Directory)
    Junit = Binary / ("Test-" + Config + ".xml")
    Expected = set(Profile["RequiredCTest"])
    Outcome = {"expected": sorted(Expected), "status": "Running"}
    Summary["tests"][Config] = Outcome
    Start = time.time_ns()

    if "WorkflowPreset" in Plan:
        Execute(Directory, Config + "-Workflow", ["cmake", "--workflow", "--preset", Plan["WorkflowPreset"]])
    else:
        if not (Binary / "CMakeCache.txt").exists() or Directory == Root:
            Execute(Directory, Config + "-Configure", ["cmake", "--preset", Profile["ConfigurePreset"]])

        Execute(Directory, Config + "-Build", ["cmake", "--build", "--preset", Plan["BuildPreset"], "--config", Config])
        Execute(Directory, Config + "-CTest", ["ctest", "--preset", Plan["TestPreset"], "--no-tests=error",
                                               "--output-on-failure", "--output-junit", Junit])

    Require((Directory / Profile["NativeApp"].format(config=Config)).is_file(), "Missing native application")
    Require(Junit.exists() and Junit.stat().st_mtime_ns >= Start, f"Missing current {Junit.name}")
    shutil.copyfile(Junit, Report / Junit.name)
    Registered = Execute(Directory, Config + "-Inventory", ["ctest", "--test-dir", Binary, "-C", Config, "--show-only=json-v1"], True)
    Cases = json.loads(Registered)["tests"]
    Names = [Case["name"] for Case in Cases]
    Outcome["registered"] = Names
    Require(set(Names) == Expected and len(Names) == len(Expected), f"Review CTest coverage. Expected {Expected}, got {Names}")

    for Case in Cases:
        First = Path(Case["command"][0])

        if First.name.lower() != "node.exe":
            Require(Config in First.parts and First.resolve().is_relative_to(Directory.resolve()), f"Wrong configuration {First}")

    Tests = Xml.parse(Junit).findall(".//testcase")
    Passed = [Case.get("name") for Case in Tests if Case.get("status") in ("run", "passed") and
              all(Case.find(Tag) is None for Tag in ("failure", "error", "skipped"))]
    Outcome["passed"] = Passed
    Require(set(Passed) == Expected and len(Passed) == len(Tests) == len(Expected), f"Unexpected test results {Passed}")

    for Suite in Profile.get("ExtraTests", []):
        Result = Execute(Directory, Config + "-" + Suite["Name"], [Suite["Program"], *Suite["Arguments"]], True)
        Require(re.search(r"\bpass\s+[1-9]\d*", Result) and not re.search(r"\b(?:fail|skipped)\s+[1-9]", Result),
                f"Incomplete {Suite['Name']} suite")
        Outcome.setdefault("extra", []).append(Suite["Name"])

    Outcome["status"] = "Pass"

def Allowed(Relative):
    Segments = [Part.casefold() for Part in Relative.parts]
    return not (Relative.is_absolute() or ".." in Segments or
                set(Segments) & {"docs", "notice.md", ".pipeline", ".git", ".vs", "cmakeuserpresets.json",
                                 "settings.yaml", "__pycache__", "cache", ".env", "node_modules"} or
                Relative.suffix.lower() in {".ohcache", ".ohvehicles", ".pkg", ".pyc", ".pdb"} or
                Relative.name.lower().endswith("tests.exe"))

def CheckZip(PathName, Source):
    with zipfile.ZipFile(PathName) as Archive:
        Paths = [Path(Name) for Name in Archive.namelist()]
        Require(Paths and Archive.testzip() is None, f"Invalid ZIP {PathName.name}")
        Require(all(Allowed(Item) for Item in Paths), f"Private or unsafe file in {PathName.name}")
        Members = [Path(*Item.parts[1:]).as_posix() for Item in Paths]
        Required = ["CMakeLists.txt", "Pipeline.bat", "Tools/Pipeline.yaml"] if Source else Profile["RequiredFiles"]

        for Item in Required:
            Require(Item in Members, f"Missing {Item} in {PathName.name}")

        if not Source:
            Require(any(Item.startswith("Licenses/") for Item in Members), "Missing licenses")

def CopyRuntimeNotices(Binary, Payload):
    Destination = Payload / "Licenses"

    for AssetsName in Profile.get("NuGetAssets", []):
        Assets = json.loads((Binary / AssetsName.format(config="Release")).read_text(encoding="utf-8-sig"))

        for Identifier, Entry in Assets["libraries"].items():
            if Entry.get("type") != "package":
                continue

            Label = Identifier.replace("/", "-")
            Require(re.fullmatch(r"[\w.+-]+", Label), "Invalid NuGet package identifier")

            for Folder in Assets["packageFolders"]:
                Source = (Path(Folder) / Entry["path"]).resolve()
                Require(Source.is_relative_to(Path(Folder).resolve()), "Unexpected package path")

                if not Source.is_dir():
                    continue

                for File in Source.iterdir():
                    if not File.is_file() or not File.name.lower().startswith(("license", "notice.", "thirdpartynotices")):
                        continue

                    Target = Destination / "NuGet" / Label / File.name
                    Target.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(File, Target)

    Packages = Profile.get("VcpkgNotices", [])

    if Packages:
        Cache = (Binary / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
        Paths = dict(re.findall(r"^([^:#/\s]+):(?:PATH|STRING|INTERNAL)=(.+)$", Cache, re.MULTILINE))

        for Package in Packages:
            Candidates = []

            if Paths.get(Package + "_DIR"):
                Candidates.append(Path(Paths[Package + "_DIR"]) / "copyright")

            if Paths.get("VCPKG_INSTALLED_DIR") and Paths.get("VCPKG_TARGET_TRIPLET"):
                Candidates.append(Path(Paths["VCPKG_INSTALLED_DIR"]) / Paths["VCPKG_TARGET_TRIPLET"] / "share" / Package / "copyright")

            Source = next((Item for Item in Candidates if Item.is_file()), None)
            Require(Source, f"Missing copyright for {Package}. Check the selected package installation.")
            Target = Destination / "Native" / Package / "copyright"
            Target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(Source, Target)

    for Prefix in Profile.get("RequiredNotices", []):
        Require(any(File.is_file() for File in Destination.glob(Prefix)), f"Missing dependency notices: {Prefix}")

def Package(Directory):
    Binary = BinaryDirectory(Directory)
    Artifacts = Report / "Artifacts"
    Artifacts.mkdir()
    Kind = Profile["Package"]
    Manifest = {}

    if Kind == "CPackZip":
        for Flavor in ["CPack", "CPackSource"]:
            Config = Binary / (Flavor + "Config.cmake")
            Execute(Binary, Flavor, ["cpack", "--config", Config, "-C", "Release", "-G", "ZIP", "-B", Artifacts])

        Archives = list(Artifacts.glob("*.zip"))
        Require(len(Archives) == 2, "Expected two CPack archives")

        for Archive in Archives:
            CheckZip(Archive, Archive.stem.endswith("-Source"))
            Manifest[Archive.name] = Digest(Archive)
    else:
        Stage = Artifacts / "Stage"
        Stage.mkdir()

        if Kind == "CMakeInstall":
            Execute(Directory, "Install", ["cmake", "--install", Binary, "--config", "Release", "--prefix", Stage])
            Payload = Stage / Profile["StagedSubdirectory"]
            Metadata = json.loads((Payload / "ModConfig.json").read_text(encoding="utf-8-sig"))
            Require(Payload.name == Metadata["ModId"] and (Payload / Metadata["ModDll"]).is_file(), "Invalid mod metadata")
        else:
            Require(Kind == "Manifest", "Unknown packaging strategy")
            Payload = Stage
            Output = Directory / Profile["OutputRoot"] / "Release"
            Paths = {Output / Name for Name in Profile["RequiredFiles"]}

            for Pattern in Profile["RuntimeGlobs"]:
                Paths.update(Output.glob(Pattern))

            for Source in sorted(Paths):
                Destination = Payload / Source.relative_to(Output)
                Destination.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(Source, Destination)

        CopyRuntimeNotices(Binary, Payload)

        for Item in Profile["RequiredFiles"]:
            Require((Payload / Item).is_file() and (Payload / Item).stat().st_size > 0, f"Missing or empty {Item}")

        Archive = Artifacts / (Profile["Name"] + ".zip")

        with zipfile.ZipFile(Archive, "w", compression=zipfile.ZIP_DEFLATED) as OutputZip:
            for File in sorted(Stage.rglob("*")):
                if not File.is_file():
                    continue

                Relative = File.relative_to(Stage)
                Require(Allowed(Relative), f"Unexpected package entry {Relative}")
                Manifest[Relative.as_posix()] = Digest(File)
                OutputZip.write(File, Relative.as_posix())

        with zipfile.ZipFile(Archive) as OutputZip:
            Require(OutputZip.testzip() is None and len(OutputZip.namelist()) == len(Manifest), "ZIP verification failed")

        Manifest[Archive.name] = Digest(Archive)

    Save(Report / "SHA256.json", Manifest)
    Summary["package"] = {"status": "Pass", "files": len(Manifest)}

def RemoveWorkspace(Work, Parent):
    Require(Work.parent == Parent.resolve() and Work == Work.resolve() and
            re.fullmatch(r"CppAudit-[a-z0-9_]{8}", Work.name), "Invalid workspace path")

    def RetryReadOnly(Operation, FileName, Problem):
        Error = Problem[1] if isinstance(Problem, tuple) else Problem
        File = Path(FileName)

        if not isinstance(Error, PermissionError) or Operation not in (os.unlink, os.remove):
            raise Error

        Info = File.lstat()
        ReadOnly = getattr(Info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_READONLY

        if not ReadOnly or not stat.S_ISREG(Info.st_mode) or Info.st_nlink != 1 or not File.resolve().is_relative_to(Work):
            raise Error

        File.chmod(stat.S_IREAD | stat.S_IWRITE)
        Operation(FileName)

    if sys.version_info >= (3, 12):
        shutil.rmtree(Work, onexc=RetryReadOnly)
    else:
        shutil.rmtree(Work, onerror=RetryReadOnly)

def Isolated(Full):
    # MSBuild's file tracker can skip dependencies under the Windows temporary directory.
    Parent = Root / ".pipeline"
    Require(Parent.resolve() == Parent, "The audit directory must be local to this checkout")
    Work = Path(tempfile.mkdtemp(prefix="CppAudit-", dir=Parent)).resolve()
    Summary["scratch"] = str(Work)
    Save(Report / "Summary.json", Summary)
    Sources = Inputs()
    Snapshot = {Item.as_posix(): Digest(Root / Item) for Item in Sources}
    Save(Report / "Inputs.json", Snapshot)
    print("Scratch", Work, flush=True)

    for Item in Sources:
        Destination = Work / Item
        Destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(Root / Item, Destination)
        Require(Digest(Destination) == Snapshot[Item.as_posix()], f"Changed while copying {Item}")

    if Full:
        Verify(Work, "Debug")

    Verify(Work, "Release")

    Tracked = [BinaryDirectory(Work) / Relative for Relative in Profile.get("IncrementalOutputs", [])]

    if Full or Tracked:
        Before = {PathName: PathName.stat().st_mtime_ns for PathName in Tracked}
        Plan = Profile["Configurations"]["Release"]
        BuildName = Plan.get("BuildPreset", Plan.get("WorkflowPreset"))
        Execute(Work, "Release-Incremental", ["cmake", "--build", "--preset", BuildName, "--config", "Release"])
        Changed = [PathName.relative_to(Work).as_posix() for PathName in Tracked if PathName.stat().st_mtime_ns != Before[PathName]]
        Summary["regenerated"] = Changed
        Require(not Changed, f"Unexpected repeat generation: {Changed}")

    Package(Work)
    Require(Sources == Inputs() and Snapshot == {Item.as_posix(): Digest(Root / Item) for Item in Sources},
            "Project changed during isolated verification")
    RemoveWorkspace(Work, Parent)
    Summary["scratchRemoved"] = True

def Main():
    Parser = argparse.ArgumentParser(description="Visual Studio C++ project pipeline")
    Parser.add_argument("Action", choices=["Doctor", "Open", "Check", "Indent", "Verify", "Package", "Audit"])
    Parser.add_argument("Config", nargs="?", choices=["Debug", "Release"])
    Options = Parser.parse_args()

    if Options.Action == "Verify" and not Options.Config:
        Parser.error("Verify requires Debug or Release")

    if Options.Config and Options.Action != "Verify" and (Options.Action != "Package" or Options.Config != "Release"):
        Parser.error("Only Verify and Package Release accept configurations")

    Report.mkdir(parents=True)
    Summary.update(action=Options.Action, created=datetime.datetime.now().astimezone().isoformat())
    print(Profile["Name"], Report, flush=True)

    try:
        Formatter = Doctor()

        if Options.Action in ("Audit", "Check", "Indent", "Package"):
            Findings = InspectSources(Root, Profile, Inputs(), Formatter, FixIndent=Options.Action == "Indent")
            Save(Report / "Style.json", Findings)
            Summary["style"] = {Key: Findings[Key] for Key in ("files", "cpp", "errors", "review")}
            Require(not Findings["errors"], f"Style errors. See {Report / 'Style.json'}")

        if Options.Action == "Open":
            Execute(Root, "Configure", ["cmake", "--preset", Profile["ConfigurePreset"]])
            Solution = Root / Profile["VisualStudioEntry"]
            Require(Solution.is_file(), "Visual Studio entry missing")
            os.startfile(Solution)
        elif Options.Action == "Verify":
            Verify(Root, Options.Config)
        elif Options.Action in ("Package", "Audit"):
            Isolated(Options.Action == "Audit")

        Summary["status"] = "Pass"
    except Exception as Error:
        Summary["status"] = "Blocked" if isinstance(Error, FileNotFoundError) else "Fail"
        Summary["reason"] = str(Error)
        print(Error, file=sys.stderr)

        for Result in Summary["tests"].values():
            if Result["status"] == "Running":
                Result["status"] = Summary["status"]
    finally:
        Save(Report / "Summary.json", Summary)
        print(Summary["status"], Report / "Summary.json", flush=True)

    return 0 if Summary["status"] == "Pass" else 1

if __name__ == "__main__":
    sys.exit(Main())
