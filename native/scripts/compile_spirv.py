#!/usr/bin/env python3
"""
Compiles a GLSL compute shader (.comp) to SPIR-V (.spv) using:
  1. glslc (if on PATH or in VULKAN_SDK)
  2. glslangValidator (if on PATH or in VULKAN_SDK)
  3. LWJGL shaderc.dll via ctypes (auto-located from RDNA4_SHADERC_DLL, local build cache,
     Gradle/MC caches, or downloaded once from Maven Central).
"""
import ctypes
import glob
import os
import shutil
import struct
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

SPIRV_MAGIC = 0x07230203
SHADERC_COMPUTE_SHADER = 2
SHADERC_STATUS_SUCCESS = 0
SHADERC_OPT_PERFORMANCE = 2
MAVEN_SHADERC_URL = (
    "https://repo1.maven.org/maven2/org/lwjgl/lwjgl-shaderc/3.4.3/"
    "lwjgl-shaderc-3.4.3-natives-windows.jar"
)


def verify_spirv(path: Path) -> None:
    data = path.read_bytes()
    if len(data) < 20 or (len(data) % 4) != 0:
        raise RuntimeError(f"Invalid SPIR-V size: {len(data)} bytes")
    magic, version = struct.unpack_from("<II", data, 0)
    if magic != SPIRV_MAGIC:
        raise RuntimeError(f"Invalid SPIR-V magic: 0x{magic:08x}")
    print(f"[SPIR-V] Verified {path.name}: {len(data)} bytes (SPIR-V {(version >> 16) & 0xFF}.{(version >> 8) & 0xFF})")


def find_cli_tool(name: str) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    vk_sdk = os.environ.get("VULKAN_SDK")
    if vk_sdk:
        cand = Path(vk_sdk) / "Bin" / (name + (".exe" if os.name == "nt" else ""))
        if cand.is_file():
            return str(cand)
    return None


def find_or_fetch_shaderc_dll(cache_dir: Path) -> Path:
    env_dll = os.environ.get("RDNA4_SHADERC_DLL")
    if env_dll and Path(env_dll).is_file():
        return Path(env_dll)

    cached_dll = cache_dir / "shaderc.dll"
    if cached_dll.is_file() and cached_dll.stat().st_size > 100_000:
        return cached_dll

    # Check common local caches for LWJGL shaderc natives jar
    search_patterns = [
        str(Path.home() / ".gradle" / "caches" / "modules-2" / "files-2.1" / "org.lwjgl" / "lwjgl-shaderc" / "*" / "*" / "*natives-windows.jar"),
    ]
    for drive in ("C:", "D:", "E:", "F:"):
        search_patterns.append(f"{drive}/mc/libraries/org/lwjgl/lwjgl-shaderc/*/*natives-windows.jar")

    jar_path: Path | None = None
    for pat in search_patterns:
        matches = sorted(glob.glob(pat), reverse=True)
        for m in matches:
            if "arm64" not in m.lower() and "x86" not in m.lower():
                jar_path = Path(m)
                break
        if jar_path:
            break

    cache_dir.mkdir(parents=True, exist_ok=True)
    if jar_path is None:
        jar_path = cache_dir / "lwjgl-shaderc-3.4.3-natives-windows.jar"
        if not jar_path.is_file():
            print(f"[SPIR-V] glslc not found; downloading LWJGL shaderc from Maven Central...")
            urllib.request.urlretrieve(MAVEN_SHADERC_URL, jar_path)

    with zipfile.ZipFile(jar_path, "r") as zf:
        for member in zf.namelist():
            if member.endswith("shaderc.dll") and "x64" in member.lower():
                with zf.open(member) as src, open(cached_dll, "wb") as dst:
                    shutil.copyfileobj(src, dst)
                return cached_dll
        for member in zf.namelist():
            if member.endswith("shaderc.dll"):
                with zf.open(member) as src, open(cached_dll, "wb") as dst:
                    shutil.copyfileobj(src, dst)
                return cached_dll

    raise RuntimeError(f"shaderc.dll not found inside {jar_path}")


def compile_with_shaderc(src_path: Path, out_path: Path, cache_dir: Path) -> None:
    dll_path = find_or_fetch_shaderc_dll(cache_dir)
    lib = ctypes.CDLL(str(dll_path))

    lib.shaderc_compiler_initialize.restype = ctypes.c_void_p
    lib.shaderc_compiler_release.argtypes = [ctypes.c_void_p]
    lib.shaderc_compile_options_initialize.restype = ctypes.c_void_p
    lib.shaderc_compile_options_release.argtypes = [ctypes.c_void_p]
    lib.shaderc_compile_options_set_optimization_level.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.shaderc_compile_into_spv.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t,
        ctypes.c_int, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_void_p
    ]
    lib.shaderc_compile_into_spv.restype = ctypes.c_void_p
    lib.shaderc_result_get_compilation_status.argtypes = [ctypes.c_void_p]
    lib.shaderc_result_get_compilation_status.restype = ctypes.c_int
    lib.shaderc_result_get_error_message.argtypes = [ctypes.c_void_p]
    lib.shaderc_result_get_error_message.restype = ctypes.c_char_p
    lib.shaderc_result_get_length.argtypes = [ctypes.c_void_p]
    lib.shaderc_result_get_length.restype = ctypes.c_size_t
    lib.shaderc_result_get_bytes.argtypes = [ctypes.c_void_p]
    lib.shaderc_result_get_bytes.restype = ctypes.POINTER(ctypes.c_ubyte)
    lib.shaderc_result_release.argtypes = [ctypes.c_void_p]

    src_bytes = src_path.read_bytes()
    compiler = lib.shaderc_compiler_initialize()
    opts = lib.shaderc_compile_options_initialize()
    if not compiler or not opts:
        raise RuntimeError("Failed to initialize shaderc")
    try:
        lib.shaderc_compile_options_set_optimization_level(opts, SHADERC_OPT_PERFORMANCE)
        res = lib.shaderc_compile_into_spv(
            compiler,
            src_bytes,
            len(src_bytes),
            SHADERC_COMPUTE_SHADER,
            src_path.name.encode("utf-8"),
            b"main",
            opts,
        )
        if not res:
            raise RuntimeError("shaderc_compile_into_spv returned NULL")
        try:
            status = lib.shaderc_result_get_compilation_status(res)
            if status != SHADERC_STATUS_SUCCESS:
                err = lib.shaderc_result_get_error_message(res)
                raise RuntimeError(f"shaderc compile failed (status={status}): {err.decode('utf-8', 'replace')}")
            length = lib.shaderc_result_get_length(res)
            ptr = lib.shaderc_result_get_bytes(res)
            spv = ctypes.string_at(ptr, length)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_bytes(spv)
            print(f"[SPIR-V] Compiled {src_path.name} -> {out_path} via shaderc ({dll_path.name})")
        finally:
            lib.shaderc_result_release(res)
    finally:
        lib.shaderc_compile_options_release(opts)
        lib.shaderc_compiler_release(compiler)


def main() -> int:
    if len(sys.argv) < 3:
        print("Usage: compile_spirv.py <input.comp> <output.spv>", file=sys.stderr)
        return 2
    src_path = Path(sys.argv[1]).resolve()
    out_path = Path(sys.argv[2]).resolve()
    out_path.parent.mkdir(parents=True, exist_ok=True)

    glslc = find_cli_tool("glslc")
    if glslc:
        print(f"[SPIR-V] Compiling {src_path.name} with glslc ({glslc})")
        subprocess.check_call([glslc, "-O", "-fshader-stage=compute", str(src_path), "-o", str(out_path)])
    else:
        glslang = find_cli_tool("glslangValidator")
        if glslang:
            print(f"[SPIR-V] Compiling {src_path.name} with glslangValidator ({glslang})")
            subprocess.check_call([glslang, "-V", "-S", "comp", str(src_path), "-o", str(out_path)])
        else:
            cache_dir = out_path.parent / "tools"
            compile_with_shaderc(src_path, out_path, cache_dir)

    verify_spirv(out_path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
