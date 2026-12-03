#include <catch_extensions.h>
#include <zero/encoding/base64.h>
#include <catch2/matchers/catch_matchers_all.hpp>

TEST_CASE("base64 encoding", "[encoding::base64]") {
    using namespace std::string_view_literals;
    REQUIRE_THAT(zero::encoding::base64::encode(std::span<const std::byte>{}), Catch::Matchers::IsEmpty());
    REQUIRE(zero::encoding::base64::encode(std::as_bytes(std::span{"hello"sv})) == "aGVsbG8=");
}

TEST_CASE("base64 decoding", "[encoding::base64]") {
    SECTION("empty") {
        const auto result = zero::encoding::base64::decode("");
        REQUIRE(result);
        REQUIRE_THAT(*result, Catch::Matchers::IsEmpty());
    }

    SECTION("invalid length") {
        REQUIRE_ERROR(zero::encoding::base64::decode("aGVsbG8"), zero::encoding::base64::DecodeError::InvalidLength);
    }

    SECTION("invalid character") {
        REQUIRE_ERROR(zero::encoding::base64::decode("ab!c"), zero::encoding::base64::DecodeError::InvalidCharacter);
        REQUIRE_ERROR(zero::encoding::base64::decode("!abc"), zero::encoding::base64::DecodeError::InvalidCharacter);
        REQUIRE_ERROR(zero::encoding::base64::decode("!!!!"), zero::encoding::base64::DecodeError::InvalidCharacter);
        REQUIRE_ERROR(
            zero::encoding::base64::decode("\xff\xff\xff\xff"),
            zero::encoding::base64::DecodeError::InvalidCharacter
        );
    }

    SECTION("invalid padding") {
        REQUIRE_ERROR(zero::encoding::base64::decode("aGVs=GVs"), zero::encoding::base64::DecodeError::InvalidPadding);
        REQUIRE_ERROR(zero::encoding::base64::decode("ab=c"), zero::encoding::base64::DecodeError::InvalidPadding);
        REQUIRE_ERROR(zero::encoding::base64::decode("a==="), zero::encoding::base64::DecodeError::InvalidPadding);
        REQUIRE_ERROR(zero::encoding::base64::decode("===="), zero::encoding::base64::DecodeError::InvalidPadding);
        REQUIRE_ERROR(zero::encoding::base64::decode("aA==aGVs"), zero::encoding::base64::DecodeError::InvalidPadding);
    }

    SECTION("valid") {
        using namespace std::string_view_literals;

        SECTION("no padding") {
            const auto result = zero::encoding::base64::decode("aGVs");
            REQUIRE(result);
            REQUIRE_THAT(*result, Catch::Matchers::RangeEquals(std::as_bytes(std::span{"hel"sv})));
        }

        SECTION("one padding") {
            const auto result = zero::encoding::base64::decode("aGVsbG8=");
            REQUIRE(result);
            REQUIRE_THAT(*result, Catch::Matchers::RangeEquals(std::as_bytes(std::span{"hello"sv})));
        }

        SECTION("two padding") {
            const auto result = zero::encoding::base64::decode("aGVsbA==");
            REQUIRE(result);
            REQUIRE_THAT(*result, Catch::Matchers::RangeEquals(std::as_bytes(std::span{"hell"sv})));
        }
    }

    SECTION("url safe alphabet") {
        const auto standard = zero::encoding::base64::decode("+/+/");
        const auto urlSafe = zero::encoding::base64::decode("-_-_");
        REQUIRE(standard);
        REQUIRE(urlSafe);
        REQUIRE(*standard == *urlSafe);
    }
}
