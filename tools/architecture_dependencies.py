#!/usr/bin/env python3
"""Check source includes against the candidate system map and a non-growing baseline."""

import argparse
import importlib.util
import json
import os
import posixpath
import re
import subprocess
import sys
from collections import Counter
from pathlib import Path

SOURCE_SUFFIXES = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
INCLUDE = re.compile(
    r'^\s*#\s*include\b\s*(?:"(?P<quoted>[^"\n]+)"|<(?P<angled>[^>\n]+)>|(?P<macro>\S+))',
    re.MULTILINE)
SYSTEM_ROW = re.compile(r"^\|[^\n]+\|$", re.MULTILINE)
INVENTORY_SPEC = importlib.util.spec_from_file_location(
    "architecture_inventory", Path(__file__).with_name("architecture_inventory.py"))
INVENTORY = importlib.util.module_from_spec(INVENTORY_SPEC)
INVENTORY_SPEC.loader.exec_module(INVENTORY)


_MAPPING_INDEX_CACHE = {}


def _mapping_index(mapping):
    key = id(mapping)
    cached = _MAPPING_INDEX_CACHE.get(key)
    if cached is not None and cached[0] is mapping:
        return cached[1]
    exact = {
        entry["path"]: entry["system"]
        for entry in mapping.get("fileMappings", [])
        if entry.get("status") != "ambiguous"
    }
    folders = tuple(
        (entry["path"], entry["system"])
        for entry in sorted(mapping.get("mappedFolders", []), key=lambda item: len(item["path"]), reverse=True)
    )
    rel_dirs = set()
    for entry in mapping.get("mappedFolders", []):
        rel_dirs.add(entry["path"].strip("/"))
    for entry in mapping.get("fileMappings", []):
        parent = posixpath.dirname(entry["path"].strip("/"))
        rel_dirs.add(parent)
    result = (exact, folders, tuple(sorted(rel_dirs)))
    _MAPPING_INDEX_CACHE[key] = (mapping, result)
    return result


def _system_for(path, mapping):
    normalized = path.as_posix() if isinstance(path, Path) else path
    exact, folders, _ = _mapping_index(mapping)
    hit = exact.get(normalized)
    if hit is not None:
        return hit
    for prefix, system in folders:
        if normalized.startswith(prefix):
            return system
    return None


def _read_systems(mapping_root):
    text = (mapping_root / "docs/architecture/system-map.md").read_text(encoding="utf-8")
    systems = {}
    for row in SYSTEM_ROW.findall(text):
        columns = [column.strip() for column in row.strip().strip("|").split("|")]
        if len(columns) < 5:
            continue
        name, tier, dependencies = columns[0], columns[1], columns[4]
        if name == "System" or name.startswith("-"):
            continue
        systems[name] = {"tier": tier, "dependencies": {item.strip() for item in dependencies.split(",") if item.strip() != "None"}}
    return systems


def _build_file_index(root):
    """Map normalized lowercase/posix relative path -> resolved Path for all files under root."""
    root = Path(root).resolve()
    root_str = str(root)
    index = {}
    skip_dirs = {".git", "build", "third_party", "resources", "samples", "installer", ".vs", "node_modules"}
    for dirpath, dirnames, filenames in os.walk(root_str):
        if dirpath == root_str:
            dirnames[:] = [d for d in dirnames if d not in skip_dirs]
        rel_dir = os.path.relpath(dirpath, root_str).replace("\\", "/")
        prefix = "" if rel_dir == "." else rel_dir + "/"
        for fn in filenames:
            rel = prefix + fn
            full = Path(dirpath) / fn
            index[rel] = full
            index[rel.lower()] = full
    return index


def _resolve_in_index(root, source, include, mapping, file_index):
    _, _, rel_dirs = _mapping_index(mapping)
    inc = include.replace("\\", "/")
    try:
        src_rel_dir = source.parent.relative_to(root).as_posix()
    except ValueError:
        src_rel_dir = ""
    candidates = []
    if src_rel_dir and src_rel_dir != ".":
        candidates.append(posixpath.normpath(f"{src_rel_dir}/{inc}"))
    else:
        candidates.append(posixpath.normpath(inc))
    candidates.append(posixpath.normpath(inc))
    candidates.append(posixpath.normpath(f"src/{inc}"))
    for d in rel_dirs:
        candidates.append(posixpath.normpath(f"{d}/{inc}") if d else posixpath.normpath(inc))

    found = set()
    for rel in candidates:
        if rel.startswith(".."):
            full = (root / rel).resolve()
            if full.is_file():
                found.add(full)
        else:
            hit = file_index.get(rel) or file_index.get(rel.lower())
            if hit is not None:
                found.add(hit)
    return found


def _resolve_include(root, source, include, mapping, source_renames=None,
                     reference_root=None, reference_source=None,
                     file_index=None, reference_index=None):
    if file_index is not None:
        found = _resolve_in_index(root, source, include, mapping, file_index)
    else:
        candidate_paths = _include_candidate_paths(root, source, include, mapping)
        found = {candidate.resolve() for candidate in candidate_paths if candidate.is_file()}
    if source_renames and reference_root and reference_source:
        if reference_index is not None:
            ref_found = _resolve_in_index(reference_root, reference_source, include, mapping, reference_index)
            reference_paths = set()
            for resolved in ref_found:
                try:
                    reference_paths.add(resolved.relative_to(reference_root).as_posix())
                except ValueError:
                    continue
        else:
            reference_candidates = _include_candidate_paths(
                reference_root, reference_source, include, mapping)
            reference_paths = set()
            for candidate in reference_candidates:
                try:
                    relative = candidate.resolve().relative_to(reference_root).as_posix()
                except ValueError:
                    continue
                if candidate.is_file():
                    reference_paths.add(relative)

        mapped_reference = {source_renames.get(path, path) for path in reference_paths}
        renamed_destinations = {source_renames[path] for path in reference_paths
                                if path in source_renames}
        mapped_destinations = {root / path for path in mapped_reference}
        moved_destinations = {root / path for path in renamed_destinations}
        if (len(mapped_destinations) == len(mapped_reference)
                and all(path.is_file() for path in mapped_destinations)):
            expanded = set(found)
            expanded.update(moved_destinations)
            # Preserve the old resolution only when the candidate's entire set is
            # exactly the reference set after proven moves. A newly added header
            # therefore cannot make a previously unique include look ambiguous.
            if expanded == {path.resolve() for path in mapped_destinations}:
                found = expanded
    if len(found) == 1:
        return next(iter(found))
    if len(found) > 1:
        return "ambiguous"
    return None


def _include_candidate_paths(root, source, include, mapping):
    _, _, rel_dirs = _mapping_index(mapping)
    candidate_paths = [source.parent / include, root / include, root / "src" / include]
    candidate_paths.extend((root / d / include) if d else (root / include) for d in rel_dirs)
    return candidate_paths


def _identity(item):
    # Key by edge (file, rule, target system), not include text. A move that renames an include
    # keeps the same forbidden edge, so it must not count as new violations. Each edge is still
    # counted, so a new forbidden include from the same file grows the baseline.
    return (item["file"], item["rule"], item["target"])


def compare_baseline(current, baseline, file_renames=None):
    file_renames = file_renames or {}
    normalized_baseline = []
    for item in baseline:
        normalized = dict(item)
        normalized["file"] = file_renames.get(normalized["file"], normalized["file"])
        normalized_baseline.append(normalized)
    now, old = Counter(map(_identity, current)), Counter(map(_identity, normalized_baseline))
    added = now - old
    removed = old - now
    return {
        "ok": not added and not removed,
        "new_violations": [list(item) for item, count in sorted(added.items()) for _ in range(count)],
        "baseline_entries_to_remove": [list(item) for item, count in sorted(removed.items()) for _ in range(count)],
    }


def _proven_source_renames(reference_root, candidate_root):
    """Map reference paths to candidate paths only for Git-detected source renames."""
    try:
        reference_head = subprocess.check_output(
            ["git", "-C", str(reference_root), "rev-parse", "HEAD"],
            text=True, stderr=subprocess.DEVNULL).strip()
        candidate_head = subprocess.check_output(
            ["git", "-C", str(candidate_root), "rev-parse", "HEAD"],
            text=True, stderr=subprocess.DEVNULL).strip()
        changes = subprocess.check_output(
            ["git", "-C", str(candidate_root), "diff", "--name-status", "-z", "--find-renames=20%",
             reference_head, candidate_head], text=True, encoding="utf-8", errors="surrogateescape",
            stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError):
        return {}

    renames = {}
    fields = changes.split("\0")
    index = 0
    while index < len(fields) - 1:
        status = fields[index]
        index += 1
        if status.startswith(("R", "C")):
            if index + 1 >= len(fields):
                return {}
            old_path, new_path = fields[index:index + 2]
            index += 2
            if (status.startswith("R") and Path(old_path).suffix.lower() in SOURCE_SUFFIXES
                    and Path(new_path).suffix.lower() in SOURCE_SUFFIXES):
                renames[old_path] = new_path
        else:
            index += 1
    return renames


def _include_key(match):
    include = match.group("quoted") or match.group("angled") or match.group("macro")
    delimiter = '"' if match.group("quoted") else "<" if match.group("angled") else None
    return delimiter, include


def check(root, mapping_root=None, source_renames=None, reference_root=None):
    root = Path(root).resolve()
    mapping_root = Path(mapping_root or root).resolve()
    mapping_path = mapping_root / "docs/architecture/system-map.json"
    mapping = json.loads(mapping_path.read_text(encoding="utf-8"))
    systems = _read_systems(mapping_root)
    file_index = _build_file_index(root)
    reference_index = _build_file_index(reference_root) if (source_renames and reference_root) else None
    reverse_renames = {new: old for old, new in source_renames.items()} if source_renames else {}
    files = sorted(path for path in (root / "src").rglob("*") if path.is_file() and path.suffix.lower() in SOURCE_SUFFIXES)
    unmapped = []
    violations = []
    includes = []
    for source in files:
        relative = source.relative_to(root).as_posix()
        owner = _system_for(relative, mapping)
        if owner is None:
            unmapped.append(relative)
        clean = INVENTORY._strip_cpp_comments(source.read_text(encoding="utf-8", errors="replace"))
        reference_source = None
        reference_include_counts = Counter()
        if source_renames and reference_root:
            old_relative = reverse_renames.get(relative, relative)
            possible_reference_source = reference_root / old_relative
            if possible_reference_source.is_file():
                reference_source = possible_reference_source
                reference_clean = INVENTORY._strip_cpp_comments(
                    reference_source.read_text(encoding="utf-8", errors="replace"))
                reference_include_counts = Counter(
                    _include_key(match) for match in INCLUDE.finditer(reference_clean))
        for include_match in INCLUDE.finditer(clean):
            delimiter, include = _include_key(include_match)
            if delimiter is None:
                includes.append({"file": relative, "include": include, "classification": "unmapped"})
                continue
            public_match = re.match(r"GoSurvey/([^/]+)/", include.replace("\\", "/"))
            if public_match:
                target_owner = public_match.group(1)
                result = {"file": relative, "include": include, "classification": "allowed", "target_system": target_owner}
                if owner is None or target_owner not in systems:
                    result["classification"] = "unmapped"
                elif target_owner != owner and target_owner not in systems.get(owner, {}).get("dependencies", set()):
                    result.update(classification="violation", rule="forbidden dependency",
                                  message=f'{relative} includes "{include}": {owner} may not depend on {target_owner} (forbidden dependency)')
                    violations.append({"file": relative, "include": include, "target": target_owner,
                                       "rule": result["rule"], "message": result["message"]})
                includes.append(result)
                continue
            include_renames = source_renames
            include_key = (delimiter, include)
            if reference_include_counts[include_key] > 0:
                reference_include_counts[include_key] -= 1
            else:
                include_renames = None
            target_path = _resolve_include(root, source, include, mapping, include_renames,
                                           reference_root, reference_source,
                                           file_index=file_index, reference_index=reference_index)
            result = {"file": relative, "include": include, "classification": "allowed"}
            if target_path is None:
                if delimiter == '"' or include.startswith("src/"):
                    result["classification"] = "unmapped"
                includes.append(result)
                continue
            if target_path == "ambiguous":
                result["classification"] = "unmapped"
                includes.append(result)
                continue
            try:
                target_relative = target_path.relative_to(root).as_posix()
            except ValueError:
                includes.append(result)
                continue
            target_owner = _system_for(Path(target_relative), mapping)
            if target_owner is None:
                result["classification"] = "unmapped"
                includes.append(result)
                continue
            if owner is None:
                result["classification"] = "unmapped"
                includes.append(result)
                continue
            if target_owner == owner:
                includes.append(result)
                continue
            allowed = target_owner in systems.get(owner, {}).get("dependencies", set())
            if not allowed:
                result.update(classification="violation", rule="forbidden dependency",
                              message=f'{relative} includes "{include}": {owner} may not depend on {target_owner} (forbidden dependency)')
            elif not include.replace("\\", "/").startswith(f"GoSurvey/{target_owner}/"):
                result.update(classification="violation", rule="private-header include",
                              message=f'{relative} includes "{include}": cross-system include must use GoSurvey/{target_owner}/ public headers (private-header include)')
            if result["classification"] == "violation":
                violations.append({"file": relative, "include": include, "target": target_owner,
                                   "rule": result["rule"], "message": result["message"]})
            includes.append(result)
    return {"includes": includes, "violations": violations, "unmapped_files": unmapped}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--baseline", type=Path, default=Path("docs/architecture/dependency-baseline.json"))
    parser.add_argument("--write-baseline", action="store_true", help="write current violations as the baseline")
    parser.add_argument("--report", type=Path, help="write all include classifications and comparison details as JSON")
    parser.add_argument("--reference-root", type=Path,
                        help="scan reference source using the candidate map; reject baseline entries absent there")
    args = parser.parse_args()
    root = args.root.resolve()
    baseline_path = args.baseline if args.baseline.is_absolute() else root / args.baseline
    path_renames = {}
    if args.reference_root:
        reference_root = args.reference_root.resolve()
        path_renames = _proven_source_renames(reference_root, root)
    result = check(root, source_renames=path_renames,
                   reference_root=args.reference_root.resolve() if args.reference_root else None)
    if args.write_baseline:
        baseline_path.parent.mkdir(parents=True, exist_ok=True)
        baseline_document = {"generatedFrom": "beta", "violations": result["violations"]}
        baseline_path.write_text(json.dumps(baseline_document, indent=2) + "\n", encoding="utf-8")
        print(f"Wrote {len(result['violations'])} violations to {baseline_path}")
    else:
        baseline_document = json.loads(baseline_path.read_text(encoding="utf-8"))
        baseline = baseline_document.get("violations", baseline_document) if isinstance(baseline_document, dict) else baseline_document
        comparison = compare_baseline(result["violations"], baseline)
        baseline_growth = None
        if args.reference_root:
            # A mapping-only change can reveal violations already present in base source. Use
            # the candidate ownership table for both scans so only source changes grow the ratchet.
            reference_violations = check(args.reference_root.resolve(), mapping_root=root)["violations"]
            baseline_growth = compare_baseline(
                baseline, reference_violations, path_renames)["new_violations"]
            comparison["ok"] = comparison["ok"] and not baseline_growth
            comparison["baseline_growth"] = baseline_growth
        result["baseline"] = comparison
        violation_messages = {_identity(item): item["message"] for item in result["violations"]}
        for item in comparison["new_violations"]:
            print(f"VIOLATION: {violation_messages[tuple(item)]}")
        for path in result["unmapped_files"]:
            print(f"UNMAPPED: {path}: no system mapping")
        for item in comparison["baseline_entries_to_remove"]:
            print(f"BASELINE SHRINK REQUIRED: {item[0]} includes {item[1]} ({item[2]})")
        for item in baseline_growth or []:
            message = violation_messages.get(tuple(item), f"{item[0]} includes {item[1]} ({item[2]})")
            print(f"BASELINE GROWTH: {message}")
        unmapped_includes = sum(item["classification"] == "unmapped" for item in result["includes"])
        print(f"Checked {len(result['includes'])} includes: {len(result['violations'])} violations, "
              f"{len(result['unmapped_files'])} unmapped files, {unmapped_includes} unmapped includes")
        if args.report:
            report_path = args.report if args.report.is_absolute() else root / args.report
            report_path.parent.mkdir(parents=True, exist_ok=True)
            report_path.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
        if not comparison["ok"]:
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
