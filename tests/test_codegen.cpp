#include <gtest/gtest.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#include <io.h>
#include <process.h>
#else
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace
{
    std::string slurp(const std::filesystem::path& path)
    {
        std::ifstream in(path, std::ios::binary);
        EXPECT_TRUE(in.good()) << path.string();
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }

    int run_codegen(const std::vector<std::string>& inputs,
                    const std::filesystem::path& output,
                    std::string* stderr_text = nullptr)
    {
        std::vector<std::string> storage;
        storage.emplace_back(ECS_CODEGEN_PATH);

        for (const std::string& input : inputs)
        {
            storage.emplace_back("--input");
            storage.push_back(input);
        }

        storage.emplace_back("--output");
        storage.push_back(output.string());

        std::filesystem::path err_path;

        if (stderr_text != nullptr)
        {
            err_path = output;
            err_path += ".stderr";
        }

#if defined(_WIN32)
        std::vector<const char*> argv;
        argv.reserve(storage.size() + 1);

        for (const std::string& arg : storage)
        {
            argv.push_back(arg.c_str());
        }

        argv.push_back(nullptr);

        int saved_stderr = -1;
        FILE* err_file = nullptr;

        if (stderr_text != nullptr)
        {
            EXPECT_EQ(fopen_s(&err_file, err_path.string().c_str(), "wb"), 0) << err_path.string();
            saved_stderr = _dup(_fileno(stderr));
            EXPECT_NE(saved_stderr, -1);

            if (err_file != nullptr && saved_stderr != -1)
            {
                _dup2(_fileno(err_file), _fileno(stderr));
            }
        }

        const intptr_t rc = _spawnv(_P_WAIT, storage.front().c_str(), argv.data());

        if (stderr_text != nullptr)
        {
            if (saved_stderr != -1)
            {
                _dup2(saved_stderr, _fileno(stderr));
                _close(saved_stderr);
            }

            if (err_file != nullptr)
            {
                std::fclose(err_file);
            }

            *stderr_text = slurp(err_path);
        }

        return static_cast<int>(rc);
#else
        int err_fd = -1;

        if (stderr_text != nullptr)
        {
            err_fd = ::open(err_path.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0644);
            EXPECT_GE(err_fd, 0) << err_path.string();
        }

        std::vector<char*> mutable_argv;
        mutable_argv.reserve(storage.size() + 1);

        for (std::string& arg : storage)
        {
            mutable_argv.push_back(arg.data());
        }

        mutable_argv.push_back(nullptr);

        const pid_t pid = ::fork();

        if (pid < 0)
        {
            if (err_fd >= 0)
            {
                ::close(err_fd);
            }

            return -1;
        }

        if (pid == 0)
        {
            if (err_fd >= 0)
            {
                ::dup2(err_fd, STDERR_FILENO);
                ::close(err_fd);
            }

            ::execv(storage.front().c_str(), mutable_argv.data());
            _exit(127);
        }

        if (err_fd >= 0)
        {
            ::close(err_fd);
        }

        int status = 0;

        if (::waitpid(pid, &status, 0) < 0)
        {
            return -1;
        }

        const int rc = WIFEXITED(status) ? WEXITSTATUS(status) : -1;

        if (stderr_text != nullptr)
        {
            *stderr_text = slurp(err_path);
        }

        return rc;
#endif
    }
} // namespace

TEST(Codegen, GoldenMatchesAndSecondRunIsByteIdentical)
{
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

TEST(Codegen, DuplicateBasenamesAreRejected)
{
    const std::filesystem::path tmp{ECS_CODEGEN_TMP_DIR};
    std::error_code ec;
    const std::filesystem::path dir_a = tmp / "dup_a";
    const std::filesystem::path dir_b = tmp / "dup_b";
    std::filesystem::create_directories(dir_a, ec);
    ASSERT_FALSE(ec) << ec.message();
    std::filesystem::create_directories(dir_b, ec);
    ASSERT_FALSE(ec) << ec.message();

    const std::filesystem::path path_a = dir_a / "foo.hpp";
    const std::filesystem::path path_b = dir_b / "foo.hpp";
    {
        std::ofstream out(path_a, std::ios::binary);
        ASSERT_TRUE(out.good());
        out << "// a\n";
    }
    {
        std::ofstream out(path_b, std::ios::binary);
        ASSERT_TRUE(out.good());
        out << "// b\n";
    }

    const std::string a = path_a.string();
    const std::string b = path_b.string();
    std::string err;
    const int rc = run_codegen({a, b}, tmp / "dup_register.cpp", &err);
    EXPECT_NE(rc, 0);
    EXPECT_NE(err.find(a), std::string::npos) << err;
    EXPECT_NE(err.find(b), std::string::npos) << err;
}

TEST(Codegen, RelationsRegisterAfterComponents)
{
    const std::filesystem::path tmp{ECS_CODEGEN_TMP_DIR};
    std::error_code ec;
    std::filesystem::create_directories(tmp, ec);
    ASSERT_FALSE(ec) << ec.message();
    const std::filesystem::path header = tmp / "relations.hpp";
    {
        std::ofstream out(header, std::ios::binary);
        ASSERT_TRUE(out.good());
        out << "struct ZebraLink {};\nECS_RELATION(ZebraLink);\n";
        out << "struct AppleLink {};\nECS_RELATION_CHILD(AppleLink);\n";
        out << "struct Pos {};\nECS_COMPONENT(Pos);\n";
    }

    const std::filesystem::path generated = tmp / "relations_register.cpp";
    ASSERT_EQ(run_codegen({header.string()}, generated), 0);
    const std::string text = slurp(generated);
    const std::string::size_type component = text.find("register_component<Pos>");
    const std::string::size_type apple = text.find("register_relation<AppleLink>");
    const std::string::size_type zebra = text.find("register_relation<ZebraLink>");
    ASSERT_NE(component, std::string::npos);
    ASSERT_NE(apple, std::string::npos);
    ASSERT_NE(zebra, std::string::npos);
    EXPECT_LT(component, apple);
    EXPECT_LT(apple, zebra);
}
