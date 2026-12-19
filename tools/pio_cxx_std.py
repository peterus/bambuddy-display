# PlatformIO extra script for the native env:
#  - passes the C++ standard to C++ compiles only. With -Werror, gcc rejects
#    `-std=c++17` on C files (the vendored TJpgDec in src/third_party/tjpgd/
#    is C), so it cannot live in build_flags;
#  - builds the third-party libraries (LVGL, ArduinoJson) without -Werror
#    and without UBSan: their warnings and LVGL's left shifts of negative
#    coordinates (fine with gcc) are not ours to fix. They keep ASan, and
#    our own code keeps both sanitizers.
Import("env")  # noqa: F821  (provided by SCons)

env.Append(CXXFLAGS=["-std=c++17"])  # noqa: F821

_DROP = {"-Werror", "-fno-sanitize-recover=undefined"}


def _relax_libdeps(env, node):  # noqa: ANN001
    # Library sources are compiled from a variant dir: look at the source.
    if "libdeps" not in node.srcnode().get_abspath():
        return node
    flags = []
    for f in env["CCFLAGS"]:
        if f in _DROP:
            continue
        if f == "-fsanitize=address,undefined":
            f = "-fsanitize=address"
        flags.append(f)
    return env.Object(node, CCFLAGS=flags)


env.AddBuildMiddleware(_relax_libdeps)  # noqa: F821
