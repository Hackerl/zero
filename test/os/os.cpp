#include <catch_extensions.h>
#include <zero/os/os.h>
#include <zero/strings.h>
#include <zero/os/process.h>
#include <catch2/matchers/catch_matchers_all.hpp>
#include <future>

#ifndef ZERO_PROCESS_PARTIAL_API
TEST_CASE("get hostname", "[os]") {
    const auto hostname = zero::os::hostname();

    const auto output = zero::error::guard(zero::os::process::Command{"hostname"}.output());
    REQUIRE(output.status.success());

    REQUIRE(zero::strings::trim({reinterpret_cast<const char *>(output.out.data()), output.out.size()}) == hostname);
}

TEST_CASE("get username", "[os]") {
    const auto username = zero::os::username();
    REQUIRE(username);

    const auto output = zero::error::guard(zero::os::process::Command{"whoami"}.output());
    REQUIRE(output.status.success());

    REQUIRE_THAT(
        (std::string{reinterpret_cast<const char *>(output.out.data()), output.out.size()}),
        Catch::Matchers::ContainsSubstring(*username)
    );
}
#endif

TEST_CASE("anonymous pipe", "[os]") {
    auto [reader, writer] = zero::os::pipe();

    auto future = std::async(
        std::launch::async,
        [&] {
            return reader.readAll();
        }
    );
    const auto input = GENERATE(take(100, randomBytes(1, 102400)));

    REQUIRE(writer.writeAll(input));
    REQUIRE(writer.close());
    REQUIRE(future.get() == input);
}
