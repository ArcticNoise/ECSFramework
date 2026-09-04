#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <process.h>
#include <string>
#include <system_error>
#include <vector>

namespace {

std::string slurp(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    EXPECT_TRUE(in.good()) << path.string();
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

int run_codegen(const std::vector<std::string>& inputs, const std::filesystem::path& output) {
    std::vector<std::string> storage;
    storage.emplace_back(ECS_CODEGEN_PATH);
    for (const std::string& input : inputs) {
        storage.emplace_back("--input");
        storage.push_back(input);
    }
    storage.emplace_back("--output");
    storage.push_back(output.string());

    std::vector<const char*> argv;
    argv.reserve(storage.size() + 1);
    for (const std::string& arg : storage) {
        argv.push_back(arg.c_str());
    }
    argv.push_back(nullptr);

    const intptr_t rc = _spawnv(_P_WAIT, storage.front().c_str(), argv.data());
    return static_cast<int>(rc);
}

} // namespace

TEST(Codegen, GoldenMatchesAndSecondRunIsByteIdentical) {
    const std::filesystem::path in_dir{ECS_CODEGEN_IN_DIR};
    const std::string components = (in_dir / "components.hpp").string();
    const std::string systems = (in_dir / "systems.hpp").string();
    const std::string golden = slurp(std::filesystem::path{ECS_CODEGEN_GOLDEN});
    ASSERT_FALSE(golden.empty());

    const std::string cmake_generated = slurp(std::filesystem::path{ECS_CODEGEN_GENERATED});
    EXPECT_EQ(cmake_generated, golden);

    const std::filesystem::path tmp{ECS_CODEGEN_TMP_DIR};
    std::error_code ec;
    std::filesystem::create_directories(tmp, ec);
    ASSERT_FALSE(ec) << ec.message();

    const std::filesystem::path out1 = tmp / "register_all_1.cpp";
    const std::filesystem::path out2 = tmp / "register_all_2.cpp";
    std::filesystem::remove(out1, ec);
    std::filesystem::remove(out2, ec);

    ASSERT_EQ(run_codegen({components, systems}, out1), 0);
    ASSERT_EQ(run_codegen({systems, components}, out2), 0);

    const std::string first = slurp(out1);
    const std::string second = slurp(out2);
    EXPECT_EQ(first, golden);
    EXPECT_EQ(second, golden);
    EXPECT_EQ(first, second);
}
