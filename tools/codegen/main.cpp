#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
    [[nodiscard]] bool is_ident_start(char c)
    {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
    }

    [[nodiscard]] bool is_ident(char c)
    {
        return is_ident_start(c) || (c >= '0' && c <= '9');
    }

    [[nodiscard]] bool is_type_char(char c)
    {
        return is_ident(c) || c == ':';
    }

    struct ScanResult
    {
        std::vector<std::string> components;
        std::vector<std::string> relations;
        std::vector<std::string> messages;
        std::vector<std::string> arrays;
        std::vector<std::string> systems;
    };

    class Scanner
    {
    public:
        explicit Scanner(std::string_view src)
            : src_(src)
        {
            if (src_.size() >= 3 && static_cast<unsigned char>(src_[0]) == 0xEF &&
                static_cast<unsigned char>(src_[1]) == 0xBB &&
                static_cast<unsigned char>(src_[2]) == 0xBF)
            {
                i_ = 3;
            }
        }

        ScanResult scan()
        {
            ScanResult result;

            while (!eof())
            {
                skip_ws_comments_and_pp();

                if (eof())
                {
                    break;
                }

                if (skip_string_or_char())
                {
                    continue;
                }

                if (try_relation_macro(result.relations))
                {
                    continue;
                }

                if (try_message_macro(result.messages))
                {
                    continue;
                }

                if (try_array_macro(result.arrays))
                {
                    continue;
                }

                if (try_component_macro(result.components))
                {
                    continue;
                }

                if (try_system_macro(result.systems))
                {
                    continue;
                }

                if (try_remember_struct())
                {
                    continue;
                }

                if (try_ecs_name(result.systems))
                {
                    continue;
                }

                ++i_;
            }

            return result;
        }

    private:
        std::string_view src_;
        std::size_t i_ = 0;
        std::string last_struct_;

        [[nodiscard]] bool eof() const
        {
            return i_ >= src_.size();
        }

        [[nodiscard]] char peek(std::size_t off = 0) const
        {
            if (i_ + off >= src_.size())
            {
                return '\0';
            }

            return src_[i_ + off];
        }

        [[nodiscard]] bool ident_boundary_before() const
        {
            if (i_ == 0)
            {
                return true;
            }

            return !is_ident(src_[i_ - 1]);
        }

        void skip_line()
        {
            while (!eof() && peek() != '\n')
            {
                ++i_;
            }

            if (!eof())
            {
                ++i_;
            }
        }

        void skip_ws_comments_and_pp()
        {
            for (;;)
            {
                if (eof())
                {
                    return;
                }

                if (std::isspace(static_cast<unsigned char>(peek())) != 0)
                {
                    ++i_;
                    continue;
                }

                if (peek() == '/' && peek(1) == '/')
                {
                    skip_line();
                    continue;
                }

                if (peek() == '/' && peek(1) == '*')
                {
                    i_ += 2;

                    while (!eof() && !(peek() == '*' && peek(1) == '/'))
                    {
                        ++i_;
                    }

                    if (!eof())
                    {
                        i_ += 2;
                    }

                    continue;
                }

                if (peek() == '#')
                {
                    ++i_;

                    while (!eof())
                    {
                        if (peek() == '\\' && peek(1) == '\n')
                        {
                            i_ += 2;
                            continue;
                        }

                        if (peek() == '\\' && peek(1) == '\r' && peek(2) == '\n')
                        {
                            i_ += 3;
                            continue;
                        }

                        if (peek() == '\n')
                        {
                            ++i_;
                            break;
                        }

                        ++i_;
                    }

                    continue;
                }

                return;
            }
        }

        bool skip_string_or_char()
        {
            const char quote = peek();

            if (quote != '"' && quote != '\'')
            {
                return false;
            }

            ++i_;

            while (!eof())
            {
                if (peek() == '\\')
                {
                    i_ += (peek(1) == '\0') ? 1 : 2;
                    continue;
                }

                if (peek() == quote)
                {
                    ++i_;
                    break;
                }

                ++i_;
            }

            return true;
        }

        [[nodiscard]] bool match_token(std::string_view token) const
        {
            if (!ident_boundary_before())
            {
                return false;
            }

            if (!src_.substr(i_).starts_with(token))
            {
                return false;
            }

            const std::size_t after = i_ + token.size();

            if (after < src_.size() && is_ident(src_[after]))
            {
                return false;
            }

            return true;
        }

        bool consume_call(std::string_view token)
        {
            if (!match_token(token))
            {
                return false;
            }

            const std::size_t saved = i_;
            i_ += token.size();
            skip_ws_comments_and_pp();

            if (peek() != '(')
            {
                i_ = saved;
                return false;
            }

            ++i_;
            return true;
        }

        std::string parse_type_name()
        {
            skip_ws_comments_and_pp();
            std::string name;

            while (!eof() && is_type_char(peek()))
            {
                name.push_back(peek());
                ++i_;
            }

            return name;
        }

        void skip_balanced_parens()
        {
            int depth = 1;

            while (!eof() && depth > 0)
            {
                skip_ws_comments_and_pp();

                if (eof())
                {
                    return;
                }

                if (skip_string_or_char())
                {
                    continue;
                }

                if (peek() == '(')
                {
                    ++depth;
                    ++i_;
                    continue;
                }

                if (peek() == ')')
                {
                    --depth;
                    ++i_;
                    continue;
                }

                ++i_;
            }
        }

        bool try_named_call(std::string_view token, std::vector<std::string>& out)
        {
            if (!consume_call(token))
            {
                return false;
            }

            std::string type = parse_type_name();
            skip_balanced_parens();

            if (!type.empty())
            {
                out.push_back(std::move(type));
            }

            return true;
        }

        bool try_relation_macro(std::vector<std::string>& out)
        {
            static constexpr std::string_view kMacros[] = {
                "ECS_RELATION_CHILD",
                "ECS_RELATION_EX",
                "ECS_RELATION",
            };

            for (const std::string_view macro : kMacros)
            {
                if (try_named_call(macro, out))
                {
                    return true;
                }
            }

            return false;
        }

        bool try_message_macro(std::vector<std::string>& out)
        {
            static constexpr std::string_view kMacros[] = {
                "ECS_MESSAGE",
            };

            for (const std::string_view macro : kMacros)
            {
                if (try_named_call(macro, out))
                {
                    return true;
                }
            }

            return false;
        }

        bool try_array_macro(std::vector<std::string>& out)
        {
            static constexpr std::string_view kMacros[] = {
                "ECS_ARRAY",
            };

            for (const std::string_view macro : kMacros)
            {
                if (try_named_call(macro, out))
                {
                    return true;
                }
            }

            return false;
        }

        bool try_component_macro(std::vector<std::string>& out)
        {
            static constexpr std::string_view kMacros[] = {
                "ECS_COMPONENT_ONEFRAME_SINGLETON",
                "ECS_COMPONENT_ONEFRAME",
                "ECS_COMPONENT_SINGLETON",
                "ECS_COMPONENT_EX",
                "ECS_COMPONENT",
            };

            for (const std::string_view macro : kMacros)
            {
                if (try_named_call(macro, out))
                {
                    return true;
                }
            }

            return false;
        }

        bool try_system_macro(std::vector<std::string>& out)
        {
            static constexpr std::string_view kMacros[] = {
                "ECS_SYSTEM_NAME",
                "ECS_SYSTEM",
            };

            for (const std::string_view macro : kMacros)
            {
                if (try_named_call(macro, out))
                {
                    return true;
                }
            }

            return false;
        }

        [[nodiscard]] bool preceded_by_enum() const
        {
            std::size_t j = i_;

            while (j > 0 && std::isspace(static_cast<unsigned char>(src_[j - 1])) != 0)
            {
                --j;
            }

            constexpr std::string_view kEnum = "enum";

            if (j < kEnum.size())
            {
                return false;
            }

            if (src_.substr(j - kEnum.size(), kEnum.size()) != kEnum)
            {
                return false;
            }

            if (j > kEnum.size() && is_ident(src_[j - kEnum.size() - 1]))
            {
                return false;
            }

            return true;
        }

        bool try_remember_struct()
        {
            if (!match_token("struct") || preceded_by_enum())
            {
                return false;
            }

            i_ += 6;
            skip_ws_comments_and_pp();

            if (match_token("alignas"))
            {
                i_ += 7;
                skip_ws_comments_and_pp();

                if (peek() == '(')
                {
                    ++i_;
                    skip_balanced_parens();
                }

                skip_ws_comments_and_pp();
            }

            last_struct_.clear();

            if (!is_ident_start(peek()))
            {
                return true;
            }

            while (!eof() && is_ident(peek()))
            {
                last_struct_.push_back(peek());
                ++i_;
            }

            return true;
        }

        bool try_ecs_name(std::vector<std::string>& out)
        {
            if (!match_token("ecs_name"))
            {
                return false;
            }

            i_ += 8;

            if (!last_struct_.empty())
            {
                out.push_back(last_struct_);
            }

            return true;
        }
    };

    void sort_unique(std::vector<std::string>& values)
    {
        std::sort(values.begin(), values.end());
        values.erase(std::unique(values.begin(), values.end()), values.end());
    }

    [[nodiscard]] std::string include_name(const std::filesystem::path& path)
    {
        return path.filename().generic_string();
    }

    [[nodiscard]] bool read_file(const std::filesystem::path& path, std::string& out)
    {
        std::ifstream in(path, std::ios::binary);

        if (!in)
        {
            return false;
        }

        out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return true;
    }

    [[nodiscard]] bool write_file(const std::filesystem::path& path, const std::string& data)
    {
        const std::filesystem::path parent = path.parent_path();

        if (!parent.empty())
        {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);

            if (ec)
            {
                return false;
            }
        }

        std::ofstream out(path, std::ios::binary | std::ios::trunc);

        if (!out)
        {
            return false;
        }

        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        return static_cast<bool>(out);
    }

    [[nodiscard]] std::string generate(const std::vector<std::string>& includes,
                                       const std::vector<std::string>& components,
                                       const std::vector<std::string>& relations,
                                       const std::vector<std::string>& messages,
                                       const std::vector<std::string>& arrays,
                                       const std::vector<std::string>& systems)
    {
        std::string out;
        out += "// AUTOGENERATED \xE2\x80\x94 do not edit\n";

        for (const std::string& inc : includes)
        {
            out += "#include \"";
            out += inc;
            out += "\"\n";
        }

        if (!includes.empty())
        {
            out += '\n';
        }

        out += "#include <ecs/ecs.hpp>\n\n";
        out += "void ecs_register_all(ecs::World& world)\n{\n";

        for (const std::string& component : components)
        {
            out += "    world.register_component<";
            out += component;
            out += ">();\n";
        }

        for (const std::string& relation : relations)
        {
            out += "    world.register_relation<";
            out += relation;
            out += ">();\n";
        }

        for (const std::string& message : messages)
        {
            out += "    world.register_message<";
            out += message;
            out += ">();\n";
        }

        for (const std::string& array : arrays)
        {
            out += "    world.register_array<";
            out += array;
            out += ">();\n";
        }

        for (const std::string& system : systems)
        {
            out += "    world.register_system<";
            out += system;
            out += ">();\n";
        }

        out += "}\n";
        return out;
    }

    void usage(const char* argv0)
    {
        std::fprintf(stderr,
                     "usage: %s --input <header> [--input <header> ...] --output <file>\n",
                     argv0 != nullptr ? argv0 : "ecs_codegen");
    }
} // namespace

int main(int argc, char** argv)
{
    std::vector<std::filesystem::path> inputs;
    std::filesystem::path output;
    bool seen_output = false;

    for (int i = 1; i < argc; ++i)
    {
        const std::string_view arg = argv[i];

        if (arg == "--input")
        {
            if (i + 1 >= argc)
            {
                std::fprintf(stderr, "ecs_codegen: --input requires a path\n");
                return 1;
            }

            inputs.emplace_back(argv[++i]);
        }
        else if (arg == "--output")
        {
            if (i + 1 >= argc)
            {
                std::fprintf(stderr, "ecs_codegen: --output requires a path\n");
                return 1;
            }

            if (seen_output)
            {
                std::fprintf(stderr, "ecs_codegen: duplicate --output\n");
                return 1;
            }

            seen_output = true;
            output = argv[++i];
        }
        else
        {
            std::fprintf(stderr, "ecs_codegen: unknown argument '%s'\n", argv[i]);
            usage(argv[0]);
            return 1;
        }
    }

    if (!seen_output)
    {
        std::fprintf(stderr, "ecs_codegen: --output is required\n");
        usage(argv[0]);
        return 1;
    }

    std::vector<std::string> includes;
    std::vector<std::string> include_paths;
    std::vector<std::string> components;
    std::vector<std::string> relations;
    std::vector<std::string> messages;
    std::vector<std::string> arrays;
    std::vector<std::string> systems;
    includes.reserve(inputs.size());
    include_paths.reserve(inputs.size());

    for (const std::filesystem::path& input : inputs)
    {
        const std::string spelling = include_name(input);
        const std::string path = input.string();

        for (std::size_t i = 0; i < includes.size(); ++i)
        {
            if (includes[i] == spelling)
            {
                std::fprintf(stderr,
                             "ecs_codegen: duplicate include name '%s' from '%s' and '%s'\n",
                             spelling.c_str(),
                             include_paths[i].c_str(),
                             path.c_str());
                return 1;
            }
        }

        includes.push_back(spelling);
        include_paths.push_back(path);
    }

    for (const std::filesystem::path& input : inputs)
    {
        std::string text;

        if (!read_file(input, text))
        {
            std::fprintf(stderr, "ecs_codegen: cannot read '%s'\n", input.string().c_str());
            return 1;
        }

        const ScanResult scanned = Scanner{text}.scan();
        components.insert(components.end(), scanned.components.begin(), scanned.components.end());
        relations.insert(relations.end(), scanned.relations.begin(), scanned.relations.end());
        messages.insert(messages.end(), scanned.messages.begin(), scanned.messages.end());
        arrays.insert(arrays.end(), scanned.arrays.begin(), scanned.arrays.end());
        systems.insert(systems.end(), scanned.systems.begin(), scanned.systems.end());
    }

    sort_unique(includes);
    sort_unique(components);
    sort_unique(relations);
    sort_unique(messages);
    sort_unique(arrays);
    sort_unique(systems);

    const std::string generated =
        generate(includes, components, relations, messages, arrays, systems);

    if (!write_file(output, generated))
    {
        std::fprintf(stderr, "ecs_codegen: cannot write '%s'\n", output.string().c_str());
        return 1;
    }

    return 0;
}
