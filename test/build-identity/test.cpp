#include "../../src/control/build_identity.h"

#include <cstdio>

int main(int argc, char** argv) {
    const std::string id = aloop::buildIdOfThisBinary();
    const std::string expected = argc > 1 ? argv[1] : "";
    const std::string commit = "0123456789abcdef0123456789abcdef01234567";
    const std::string record = "{\n  \"commit\": \"" + commit + "\",\n  \"build_id\": \"" + id + "\"\n}\n";
    int failures = 0;
    const auto check = [&](bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok  " : "FAIL", what); failures += !ok; };
    check(!expected.empty() && id == expected, "the binary reads its own build id as readelf prints it");
    check(aloop::commitOfBuild(record, id) == commit, "a record of this build names its commit");
    check(aloop::commitOfBuild(record, id + "00").empty(), "a record of another build names nothing");
    check(aloop::commitOfBuild("", id).empty(), "a missing record names nothing");
    check(aloop::commitOfBuild("{\"commit\": \"x\"}", "").empty(), "a binary without a build id names nothing");
    return failures != 0;
}
