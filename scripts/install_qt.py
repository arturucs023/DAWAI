#!/usr/bin/env python3
"""Instalador reproducible de Qt 6.12.1 (MSVC 2022 x64) desde el repositorio oficial.

Motivo: aqtinstall 3.3.0 no soporta el nuevo layout de repositorio de Qt 6.12
(el metadata vive en online/qtsdkrepository/windows_x86/desktop/qt6_6121/
qt6_6121_msvc2022_64/Updates.xml). El Qt Online Installer exige cuenta Qt.
Este script descarga el metadata y los archivos .7z oficiales, verifica
SHA-256 de Updates.xml y SHA-1 de cada archivo, y los extrae en el destino.

Uso:
  python scripts/install_qt.py --outputdir C:/Qt
  python scripts/install_qt.py --outputdir C:/Qt --dry-run

Dependencias: Python 3.10+ y 7-Zip (7z.exe) o el paquete `py7zr` (lo instala aqtinstall).
"""
from __future__ import annotations

import argparse
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import urllib.request
import xml.etree.ElementTree as ET

DEFAULT_VERSION = "6.12.1"
DEFAULT_ARCH = "win64_msvc2022_64"
REPO_ROOT = "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop"
# Archivos del paquete base y addons que necesita DAWAI Studio (Core, Gui, Qml, Quick,
# QuickControls2, QuickDialogs2, QuickLayouts, Svg, Test, QuickTest, tools de build).
BASE_ARCHIVES = ("qtbase", "qtsvg", "qtdeclarative", "qttools")
ADDON_PACKAGES = ("qtshadertools",)


def log(msg: str) -> None:
    print(f"[install_qt] {msg}", flush=True)


def fetch_bytes(url: str, timeout: int = 60) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": "dawai-install-qt/1.0"})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def download(url: str, dest: pathlib.Path, timeout: int = 60) -> None:
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_suffix(dest.suffix + ".part")
    req = urllib.request.Request(url, headers={"User-Agent": "dawai-install-qt/1.0"})
    with urllib.request.urlopen(req, timeout=timeout) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f, length=1024 * 1024)
    tmp.replace(dest)


def sha256_file(path: pathlib.Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def sha1_file(path: pathlib.Path) -> str:
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def find_7z() -> str | None:
    exe = shutil.which("7z") or shutil.which("7za")
    if exe:
        return exe
    for cand in (
        pathlib.Path(r"C:\Program Files\7-Zip\7z.exe"),
        pathlib.Path(r"C:\Program Files (x86)\7-Zip\7z.exe"),
    ):
        if cand.exists():
            return str(cand)
    return None


def extract_archive(archive: pathlib.Path, dest: pathlib.Path) -> None:
    exe = find_7z()
    if exe:
        dest.mkdir(parents=True, exist_ok=True)
        res = subprocess.run([exe, "x", "-y", f"-o{dest}", str(archive)],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if res.returncode != 0:
            raise RuntimeError(f"7z fallo extrayendo {archive.name}:\n{res.stdout[-2000:]}")
        return
    try:
        import py7zr  # type: ignore
    except ImportError as e:
        raise RuntimeError("Se necesita 7-Zip (7z.exe) o el paquete Python 'py7zr'") from e
    dest.mkdir(parents=True, exist_ok=True)
    with py7zr.SevenZipFile(archive, mode="r") as z:
        z.extractall(path=dest)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--version", default=DEFAULT_VERSION)
    ap.add_argument("--arch", default=DEFAULT_ARCH)
    ap.add_argument("--outputdir", default=r"C:\Qt")
    ap.add_argument("--cache", default=str(pathlib.Path(os.environ.get("LOCALAPPDATA", ".")) / "QtInstallerCache"))
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--force", action="store_true", help="Reinstala aunque Qt6Config.cmake exista")
    args = ap.parse_args()

    ver = args.version
    digits = ver.replace(".", "")
    arch = args.arch
    # Layout nuevo (Qt >= 6.12): qt6_<digits>/qt6_<digits>_<msvc2022_64>/Updates.xml
    arch_suffix = arch.replace("win64_", "").replace("win32_", "")
    repo_dir = f"{REPO_ROOT}/qt6_{digits}/qt6_{digits}_{arch_suffix}"
    out_root = pathlib.Path(args.outputdir)
    qt_dir = out_root / ver / arch_suffix
    qt_config = qt_dir / "lib" / "cmake" / "Qt6" / "Qt6Config.cmake"
    if qt_config.exists() and not args.force:
        log(f"Qt ya instalado en {qt_dir} ({qt_config}) - usa --force para reinstalar")
        return 0

    log(f"Repositorio oficial: {repo_dir}")
    meta_path = pathlib.Path(args.cache) / f"Updates_{digits}.xml"
    meta_hash = pathlib.Path(args.cache) / f"Updates_{digits}.xml.sha256"
    if args.dry_run:
        log("dry-run: se descargaria Updates.xml + archivos .7z")
    download(f"{repo_dir}/Updates.xml", meta_path, timeout=120)
    download(f"{repo_dir}/Updates.xml.sha256", meta_hash, timeout=60)
    expected_sha256 = meta_hash.read_text(encoding="utf-8").split()[0].strip().lower()
    actual_sha256 = sha256_file(meta_path)
    if expected_sha256 != actual_sha256:
        raise RuntimeError(f"Updates.xml SHA-256 no coincide ({actual_sha256} != {expected_sha256})")
    log(f"Updates.xml verificado (sha256 {actual_sha256[:16]}...)")

    root = ET.parse(meta_path).getroot()
    packages: dict[str, ET.Element] = {}
    for p in root.findall("PackageUpdate"):
        name = p.findtext("Name") or ""
        packages[name] = p

    base_pkg = f"qt.qt6.{digits}.{arch}"
    selected: list[tuple[str, str, str]] = []  # (package, version, archive)
    if base_pkg not in packages:
        raise RuntimeError(f"Paquete base no encontrado en el repositorio: {base_pkg}")
    bp = packages[base_pkg]
    bver = bp.findtext("Version") or ""
    barchives = [a.strip() for a in (bp.findtext("DownloadableArchives") or "").split(",") if a.strip()]
    for prefix in BASE_ARCHIVES:
        matches = [a for a in barchives if a.startswith(prefix + "-")]
        if not matches:
            raise RuntimeError(f"Archivo no encontrado para {prefix} en {base_pkg}: {barchives}")
        selected.append((base_pkg, bver, matches[0]))
    for mod in ADDON_PACKAGES:
        pkg = f"qt.qt6.{digits}.addons.{mod}.{arch}"
        if pkg not in packages:
            raise RuntimeError(f"Modulo no encontrado en el repositorio: {pkg}")
        p = packages[pkg]
        ver_p = p.findtext("Version") or ""
        archives = [a.strip() for a in (p.findtext("DownloadableArchives") or "").split(",") if a.strip()]
        if not archives:
            raise RuntimeError(f"Sin archivos para {pkg}")
        for a in archives:
            selected.append((pkg, ver_p, a))

    cache_dir = pathlib.Path(args.cache) / f"{digits}_{arch}"
    total = 0
    for pkg, ver_p, archive in selected:
        url = f"{repo_dir}/{pkg}/{ver_p}{archive}"
        dest = cache_dir / f"{ver_p}{archive}"
        if not dest.exists() or args.force:
            log(f"Descargando {archive} ...")
            if not args.dry_run:
                download(url, dest, timeout=120)
        else:
            log(f"En cache: {archive}")
        if args.dry_run:
            continue
        # Verificacion SHA-1 contra el .sha1 oficial (uno por linea, primer token = hash del .7z)
        sha1_url = url + ".sha1"
        try:
            sha1_txt = fetch_bytes(sha1_url, timeout=30).decode("utf-8", "replace")
            expected = sha1_txt.split()[0].strip().lower()
            actual = sha1_file(dest)
            if expected != actual:
                raise RuntimeError(f"SHA-1 no coincide para {archive}: {actual} != {expected}")
            log(f"SHA-1 OK {archive}")
        except RuntimeError:
            raise
        except Exception as e:  # red caida al pedir hash: abortar por seguridad
            raise RuntimeError(f"No se pudo verificar SHA-1 de {archive}: {e}") from e
        total += dest.stat().st_size

    if args.dry_run:
        log("dry-run completado; no se ha extraido nada")
        return 0

    log(f"Extrayendo {len(selected)} archivos en {qt_dir} ...")
    qt_dir.mkdir(parents=True, exist_ok=True)
    for pkg, ver_p, archive in selected:
        dest = cache_dir / f"{ver_p}{archive}"
        extract_archive(dest, qt_dir)

    if not qt_config.exists():
        raise RuntimeError(f"Instalacion incompleta: no existe {qt_config}")
    log(f"Qt {ver} ({arch}) instalado en: {qt_dir}")
    log(f"Qt6Config.cmake: {qt_config}")
    log(f"Tamano descargado (7z): {total / (1024*1024):.1f} MB")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        print(f"[install_qt] ERROR: {e}", file=sys.stderr)
        sys.exit(1)
