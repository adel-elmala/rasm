#include "renderer/wgslPrune.h"

#include <algorithm>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace rasm
{
    namespace
    {
        enum class StatementKind : uint8_t
        {
            OTHER,
            DECLARATION, // var or let, with or without a value
            ASSIGNMENT,  // a local, or an element of it, takes a value
            FIELD_STORE, // a field of a local struct, or a part of one, takes a value
        };

        // A name the line reads, and the field after it (0: the name alone).
        struct Read
        {
            uint32_t name = 0;
            uint32_t field = 0;
        };

        struct Statement
        {
            StatementKind kind = StatementKind::OTHER;
            uint32_t target = 0; // the declared or written local
            uint32_t targetField = 0;
            uint32_t copyOf = 0; // the local the value is a copy of: "var b : T = a;", "b = a;"
            bool pure = false;   // what it computes has no side effect
            bool removed = false;
            uint32_t firstRead = 0;
            uint32_t readCount = 0;
        };

        struct NameUse
        {
            uint32_t reads = 0;
            uint32_t bareReads = 0; // reads not followed by a field
            uint32_t stores = 0;
            bool local = false;                 // declared with var or let in a function
            std::vector<uint32_t> declarations; // one, unless two functions have a local of the name
            std::vector<uint32_t> assignments;
            std::vector<uint32_t> fieldStores;
            std::vector<uint32_t> copiedFrom; // the locals it is a copy of: a read of it reads them too
        };
    }

    namespace
    {
        bool isIdentifierStart(char c)
        {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
        }

        bool isIdentifierChar(char c)
        {
            return isIdentifierStart(c) || (c >= '0' && c <= '9');
        }

        size_t skipSpaces(std::string_view line, size_t at)
        {
            while (at < line.size() && line[at] == ' ')
                ++at;
            return at;
        }

        size_t identifierEnd(std::string_view line, size_t at)
        {
            while (at < line.size() && isIdentifierChar(line[at]))
                ++at;
            return at;
        }

        // Past the bracket that closes the one at at.
        size_t skipBrackets(std::string_view line, size_t at, char open, char close)
        {
            int depth = 0;
            for (; at < line.size(); ++at)
            {
                if (line[at] == open)
                    ++depth;
                else if (line[at] == close && --depth == 0)
                    return at + 1;
            }
            return std::string_view::npos;
        }

        // An = that assigns: not part of ==, <=, >=, != or a compound assignment.
        bool isAssignment(std::string_view line, size_t at)
        {
            if (at >= line.size() || line[at] != '=' || (at + 1 < line.size() && line[at + 1] == '='))
                return false;
            const char before = at > 0 ? line[at - 1] : ' ';
            return before == ' ' || isIdentifierChar(before) || before == ']' || before == ')';
        }

        // The functions with no side effects Slang's loads and conversions call: WGSL's conversions and the text's struct
        // types construct values, and Slang's constructors are named <type>_x24init_<n>.
        bool isPureFunction(std::string_view name, const std::unordered_set<std::string_view> &structs)
        {
            if (structs.count(name) > 0)
                return true;
            static const std::string_view PURE[] = {"bitcast", "u32", "i32", "f32", "f16", "bool", "vec2", "vec3", "vec4", "mat2x2", "mat2x3", "mat2x4", "mat3x2", "mat3x3", "mat3x4",
                                                    "mat4x2", "mat4x3", "mat4x4", "array", "select"};
            if (std::find(std::begin(PURE), std::end(PURE), name) != std::end(PURE))
                return true;
            const size_t init = name.rfind("_x24init_");
            return init != std::string_view::npos && init + 9 < name.size() && identifierEnd(name, init + 9) == name.size();
        }

        bool isPure(std::string_view expression, const std::unordered_set<std::string_view> &structs)
        {
            for (size_t at = 0; at < expression.size();)
            {
                if (!isIdentifierStart(expression[at]) || (at > 0 && isIdentifierChar(expression[at - 1])))
                {
                    ++at;
                    continue;
                }
                const size_t end = identifierEnd(expression, at);
                const std::string_view name = expression.substr(at, end - at);
                size_t next = skipSpaces(expression, end);
                if (next < expression.size() && expression[next] == '<' && isPureFunction(name, structs))
                    next = skipSpaces(expression, skipBrackets(expression, next, '<', '>'));
                if (next < expression.size() && expression[next] == '(' && !isPureFunction(name, structs))
                    return false;
                at = end;
            }
            return true;
        }

        // A vector's components: x, y, z, w or r, g, b, a, one to four of them. A store to some (v.xyz = ..., v.x = ...)
        // is read by a read of any others (v.w, v.xy), so it stays while the vector is read at all.
        bool isSwizzle(std::string_view field)
        {
            if (field.empty() || field.size() > 4)
                return false;
            return field.find_first_not_of("xyzw") == std::string_view::npos || field.find_first_not_of("rgba") == std::string_view::npos;
        }

        std::string_view trim(std::string_view text)
        {
            const size_t begin = text.find_first_not_of(' ');
            const size_t end = text.find_last_not_of(' ');
            return begin == std::string_view::npos ? std::string_view() : text.substr(begin, end + 1 - begin);
        }

        class Pruner
        {
        public:
            explicit Pruner(std::string_view text) : text(text)
            {
                ids.emplace(std::string_view(), 0);
                uses.emplace_back();
            }

            // Lines, their statements and reads; then the counts, a copy's reads counted for what it copies too; then
            // every statement whose result nothing reads goes, until none is left.
            void run(std::string &out)
            {
                for (size_t start = 0; start <= text.size();)
                {
                    const size_t end = std::min(text.find('\n', start), text.size());
                    lines.push_back(text.substr(start, end - start));
                    start = end + 1;
                    if (end == text.size())
                        break;
                }
                statements.resize(lines.size());
                for (std::string_view line : lines)
                {
                    if (line.compare(0, 7, "struct ") == 0)
                    {
                        const size_t name = skipSpaces(line, 7);
                        structs.insert(line.substr(name, identifierEnd(line, name) - name));
                    }
                }
                for (uint32_t i = 0; i < lines.size(); ++i)
                    parse(i);
                for (const Statement &statement : statements)
                {
                    if (statement.copyOf != 0)
                        uses[statement.target].copiedFrom.push_back(statement.copyOf);
                }
                std::vector<uint32_t> work;
                for (const Read &read : reads)
                    count(read, 1, work);
                work.clear();
                for (uint32_t i = 0; i < statements.size(); ++i)
                {
                    if (statements[i].kind != StatementKind::OTHER)
                        work.push_back(i);
                }
                while (!work.empty())
                {
                    const uint32_t index = work.back();
                    work.pop_back();
                    if (isDead(statements[index]))
                        remove(index, work);
                }
                out.clear();
                out.reserve(text.size());
                // The last line, after the text's last line break or the whole text, is never a statement: it stays.
                for (uint32_t i = 0; i < statements.size(); ++i)
                {
                    if (statements[i].removed)
                        continue;
                    out.append(lines[i]);
                    if (i + 1 < statements.size())
                        out.push_back('\n');
                }
            }

        private:
            uint32_t intern(std::string_view name)
            {
                const auto [found, added] = ids.emplace(name, static_cast<uint32_t>(ids.size()));
                if (added)
                    uses.emplace_back();
                return found->second;
            }

            static uint64_t fieldKey(uint32_t name, uint32_t field)
            {
                return (static_cast<uint64_t>(name) << 32) | field;
            }

            // What the line is, and the names it reads: an identifier after a '.' is a field, the declared name and an
            // assignment's target are not reads, nor is the local a copy copies (its reads go to the copy's count).
            void parse(uint32_t index)
            {
                const std::string_view line = lines[index];
                Statement &statement = statements[index];
                statement.firstRead = static_cast<uint32_t>(reads.size());
                const size_t begin = skipSpaces(line, 0);
                const size_t last = line.find_last_not_of(" \r");
                const bool single = last != std::string_view::npos && line[last] == ';';
                size_t targetAt = std::string_view::npos;
                size_t value = std::string_view::npos; // where the computed value starts
                if (single && (line.compare(begin, 4, "var ") == 0 || line.compare(begin, 4, "let ") == 0))
                {
                    const size_t name = skipSpaces(line, begin + 4);
                    const size_t nameEnd = identifierEnd(line, name);
                    if (nameEnd > name)
                    {
                        statement.kind = StatementKind::DECLARATION;
                        statement.target = intern(line.substr(name, nameEnd - name));
                        uses[statement.target].local = true;
                        uses[statement.target].declarations.push_back(index);
                        targetAt = name;
                        value = last;
                        for (size_t at = nameEnd; at < last; ++at)
                        {
                            if (isAssignment(line, at))
                            {
                                value = at + 1;
                                break;
                            }
                        }
                    }
                }
                else if (single && begin < line.size() && isIdentifierStart(line[begin]))
                {
                    const size_t nameEnd = identifierEnd(line, begin);
                    size_t at = nameEnd;
                    uint32_t field = 0;
                    while (at != std::string_view::npos && at < line.size())
                    {
                        if (line[at] == '.' && at + 1 < line.size() && isIdentifierStart(line[at + 1]))
                        {
                            const size_t fieldEnd = identifierEnd(line, at + 1);
                            // A store to a vector's components is an assignment to the vector (isSwizzle).
                            if (at == nameEnd && !isSwizzle(line.substr(at + 1, fieldEnd - at - 1)))
                                field = intern(line.substr(at + 1, fieldEnd - at - 1));
                            at = fieldEnd;
                        }
                        else if (line[at] == '[')
                            at = skipBrackets(line, at, '[', ']');
                        else
                            break;
                    }
                    const size_t equals = at == std::string_view::npos ? at : skipSpaces(line, at);
                    if (equals != std::string_view::npos && isAssignment(line, equals))
                    {
                        statement.kind = field != 0 ? StatementKind::FIELD_STORE : StatementKind::ASSIGNMENT;
                        statement.target = intern(line.substr(begin, nameEnd - begin));
                        statement.targetField = field;
                        NameUse &target = uses[statement.target];
                        target.stores++;
                        if (field != 0)
                        {
                            target.fieldStores.push_back(index);
                            fieldStores[fieldKey(statement.target, field)].push_back(index);
                        }
                        else
                            target.assignments.push_back(index);
                        targetAt = begin;
                        value = equals + 1;
                    }
                }
                size_t copyAt = std::string_view::npos;
                if (statement.kind != StatementKind::OTHER)
                {
                    const std::string_view computed = value < last ? line.substr(value, last - value) : std::string_view();
                    // An assignment's indices are read and computed too (target[index] = ...).
                    const std::string_view written = statement.kind == StatementKind::DECLARATION ? std::string_view() : line.substr(begin, value - begin);
                    statement.pure = isPure(computed, structs) && isPure(written, structs);
                    const std::string_view copied = trim(computed);
                    if (statement.kind != StatementKind::FIELD_STORE && !copied.empty() && identifierEnd(copied, 0) == copied.size() && isIdentifierStart(copied[0]) &&
                        written.find('[') == std::string_view::npos)
                    {
                        statement.copyOf = intern(copied);
                        copyAt = static_cast<size_t>(copied.data() - line.data());
                    }
                }

                for (size_t at = 0; at < line.size();)
                {
                    if (!isIdentifierStart(line[at]) || (at > 0 && isIdentifierChar(line[at - 1])))
                    {
                        ++at;
                        continue;
                    }
                    const size_t end = identifierEnd(line, at);
                    const bool member = at > 0 && line[at - 1] == '.';
                    if (!member && at != targetAt && at != copyAt)
                    {
                        Read read = {.name = intern(line.substr(at, end - at))};
                        if (end + 1 < line.size() && line[end] == '.' && isIdentifierStart(line[end + 1]))
                            read.field = intern(line.substr(end + 1, identifierEnd(line, end + 1) - end - 1));
                        reads.push_back(read);
                    }
                    at = end;
                }
                statement.readCount = static_cast<uint32_t>(reads.size()) - statement.firstRead;
            }

            // A read of the name, and of each local it is a copy of. A count that reaches 0 queues the statements it
            // kept: a name no longer read, its declarations and assignments; a field no longer read, its stores; a name
            // no longer read whole, every field store.
            void count(const Read &read, int delta, std::vector<uint32_t> &work)
            {
                names.assign(1, read.name);
                seen.clear();
                while (!names.empty())
                {
                    const uint32_t name = names.back();
                    names.pop_back();
                    if (std::find(seen.begin(), seen.end(), name) != seen.end())
                        continue;
                    seen.push_back(name);
                    NameUse &use = uses[name];
                    use.reads += delta;
                    if (use.reads == 0)
                    {
                        work.insert(work.end(), use.declarations.begin(), use.declarations.end());
                        work.insert(work.end(), use.assignments.begin(), use.assignments.end());
                    }
                    if (read.field == 0)
                    {
                        use.bareReads += delta;
                        if (use.bareReads == 0)
                            work.insert(work.end(), use.fieldStores.begin(), use.fieldStores.end());
                    }
                    else
                    {
                        uint32_t &fieldCount = fieldReads[fieldKey(name, read.field)];
                        fieldCount += delta;
                        if (fieldCount == 0 && use.bareReads == 0)
                        {
                            const auto stores = fieldStores.find(fieldKey(name, read.field));
                            if (stores != fieldStores.end())
                                work.insert(work.end(), stores->second.begin(), stores->second.end());
                        }
                    }
                    names.insert(names.end(), use.copiedFrom.begin(), use.copiedFrom.end());
                }
            }

            bool isDead(const Statement &statement) const
            {
                if (statement.removed || !statement.pure)
                    return false;
                const NameUse &use = uses[statement.target];
                switch (statement.kind)
                {
                case StatementKind::DECLARATION:
                    return use.reads == 0 && use.stores == 0;
                case StatementKind::ASSIGNMENT:
                    return use.local && use.reads == 0;
                case StatementKind::FIELD_STORE:
                {
                    if (!use.local || use.bareReads > 0)
                        return false;
                    const auto found = fieldReads.find(fieldKey(statement.target, statement.targetField));
                    return found == fieldReads.end() || found->second == 0;
                }
                default:
                    return false;
                }
            }

            // The line goes, and what it read and wrote is counted out. A local no longer written queues its declaration.
            void remove(uint32_t index, std::vector<uint32_t> &work)
            {
                Statement &statement = statements[index];
                statement.removed = true;
                for (uint32_t i = statement.firstRead; i < statement.firstRead + statement.readCount; ++i)
                    count(reads[i], -1, work);
                if (statement.kind != StatementKind::DECLARATION)
                {
                    NameUse &target = uses[statement.target];
                    if (--target.stores == 0)
                        work.insert(work.end(), target.declarations.begin(), target.declarations.end());
                }
            }

            std::string_view text;
            std::vector<std::string_view> lines;
            std::vector<Statement> statements;
            std::vector<Read> reads;
            std::unordered_map<std::string_view, uint32_t> ids;
            std::vector<NameUse> uses;
            std::unordered_map<uint64_t, uint32_t> fieldReads;
            std::unordered_map<uint64_t, std::vector<uint32_t>> fieldStores;
            std::unordered_set<std::string_view> structs;
            std::vector<uint32_t> names; // count's, kept for their memory
            std::vector<uint32_t> seen;
        };
    }

    namespace
    {
        // Every = that stores: also a compound assignment's, not a comparison's.
        bool isStore(std::string_view text, size_t at)
        {
            if (text[at] != '=' || at == 0 || (at + 1 < text.size() && text[at + 1] == '='))
                return false;
            const char before = text[at - 1];
            if (before == '<' || before == '>') // a shift's (<<=), or a comparison
                return at > 1 && text[at - 2] == before;
            return before != '=' && before != '!';
        }

        std::string_view firstIdentifier(std::string_view text)
        {
            size_t at = 0;
            while (at < text.size() && !isIdentifierStart(text[at]))
                ++at;
            return text.substr(at, identifierEnd(text, at) - at);
        }

        // The names a statement writes after their declaration: an assignment's or an increment's first name, and every
        // name whose address is taken (a function may write through it).
        std::unordered_set<std::string_view> findWrittenNames(std::string_view text)
        {
            std::unordered_set<std::string_view> names;
            size_t statement = 0;
            for (size_t at = 0; at < text.size(); ++at)
            {
                const char c = text[at];
                if (c == ';' || c == '{' || c == '}')
                    statement = at + 1;
                else if (c == '&' && at + 1 < text.size() && (text[at + 1] == '&' || text[at + 1] == ' ')) // a && b, a & b
                    ++at;
                else if (c == '&')
                    names.insert(firstIdentifier(text.substr(at, text.find(';', at) - at)));
                else if (isStore(text, at) || ((c == '+' || c == '-') && at + 1 < text.size() && text[at + 1] == c))
                {
                    const std::string_view name = firstIdentifier(text.substr(statement, at - statement));
                    if (name != "var" && name != "let" && name != "const")
                        names.insert(name);
                }
            }
            return names;
        }

        // "var<uniform> <name> : <type>;", with its binding before it.
        struct Uniform
        {
            std::string_view name;
            std::string_view type;
        };

        std::vector<Uniform> findUniforms(std::string_view text)
        {
            constexpr std::string_view UNIFORM = "var<uniform> ";
            std::vector<Uniform> uniforms;
            for (size_t at = text.find(UNIFORM); at != std::string_view::npos; at = text.find(UNIFORM, at + 1))
            {
                const std::string_view declaration = text.substr(at + UNIFORM.size(), text.find(';', at) - at - UNIFORM.size());
                const size_t colon = declaration.find(':');
                if (colon != std::string_view::npos)
                    uniforms.push_back({.name = trim(declaration.substr(0, colon)), .type = trim(declaration.substr(colon + 1))});
            }
            return uniforms;
        }

        // A line "var <name> : <type> = <value>;". Any other line has no name.
        struct LocalVariable
        {
            std::string_view name;
            std::string_view value;
        };

        LocalVariable parseLocalVariable(std::string_view line)
        {
            line = trim(line);
            const size_t equals = line.find(" = ");
            if (line.compare(0, 4, "var ") != 0 || equals == std::string_view::npos || line.back() != ';')
                return {};
            return {.name = line.substr(4, identifierEnd(line, 4) - 4), .value = trim(line.substr(equals + 3, line.size() - equals - 4))};
        }

        struct StructField
        {
            std::string_view name;
            std::string_view type;
        };

        // The fields of the text's structs: a line "<attributes> <name> : <type>," each.
        std::unordered_map<std::string_view, std::vector<StructField>> findStructs(std::string_view text)
        {
            constexpr std::string_view STRUCT = "struct ";
            std::unordered_map<std::string_view, std::vector<StructField>> structs;
            for (size_t at = text.find(STRUCT); at != std::string_view::npos; at = text.find(STRUCT, at + 1))
            {
                if (at > 0 && isIdentifierChar(text[at - 1]))
                    continue;
                std::vector<StructField> &fields = structs[text.substr(at + STRUCT.size(), identifierEnd(text, at + STRUCT.size()) - at - STRUCT.size())];
                const size_t end = text.find('}', at);
                for (size_t colon = text.find(" : ", at); colon < end; colon = text.find(" : ", colon + 1))
                {
                    const size_t name = text.rfind(' ', colon - 1) + 1;
                    const size_t lineEnd = text.find('\n', colon);
                    fields.push_back({.name = text.substr(name, colon - name), .type = text.substr(colon + 3, text.rfind(',', lineEnd) - colon - 3)});
                }
            }
            return structs;
        }

        // A local struct, declared without a value and used only a field at a time.
        struct SplitLocal
        {
            const std::vector<StructField> *fields = nullptr;
            std::unordered_set<std::string_view> used;
        };

        // Whether the name at the position is the one of "var <name> : <type>;". Then type is the type's name.
        bool isBareDeclaration(std::string_view text, size_t at, size_t end, std::string_view &type)
        {
            if (at < 4 || text.compare(at - 4, 4, "var ") != 0 || text.compare(end, 3, " : ") != 0)
                return false;
            const size_t typeEnd = identifierEnd(text, end + 3);
            type = text.substr(end + 3, typeEnd - end - 3);
            return typeEnd < text.size() && text[typeEnd] == ';';
        }

        std::unordered_map<std::string_view, SplitLocal> findSplitLocals(std::string_view text, const std::unordered_map<std::string_view, std::vector<StructField>> &structs)
        {
            std::unordered_map<std::string_view, SplitLocal> locals;
            std::string_view type;
            for (size_t at = text.find("var "); at != std::string_view::npos; at = text.find("var ", at + 1))
            {
                const size_t end = identifierEnd(text, at + 4);
                if (isBareDeclaration(text, at + 4, end, type) && structs.count(type) > 0)
                    locals[text.substr(at + 4, end - at - 4)].fields = &structs.at(type);
            }
            for (size_t at = 0; at < text.size();)
            {
                if (!isIdentifierChar(text[at]))
                {
                    ++at;
                    continue;
                }
                const size_t end = identifierEnd(text, at);
                const auto found = at > 0 && text[at - 1] == '.' ? locals.end() : locals.find(text.substr(at, end - at));
                if (found != locals.end())
                {
                    if (end < text.size() && text[end] == '.')
                        found->second.used.insert(text.substr(end + 1, identifierEnd(text, end + 1) - end - 1));
                    else if (!isBareDeclaration(text, at, end, type) || structs.count(type) == 0 || &structs.at(type) != found->second.fields)
                        locals.erase(found);
                }
                at = end;
            }
            return locals;
        }

        constexpr std::string_view SPLIT_NAME = "_field_";

        // Each such local becomes a variable per field that is used: "s.a" is "s_field_a".
        std::string splitLocalStructs(std::string_view text)
        {
            const std::unordered_map<std::string_view, std::vector<StructField>> structs = findStructs(text);
            const std::unordered_map<std::string_view, SplitLocal> locals = findSplitLocals(text, structs);
            std::string out;
            out.reserve(text.size());
            for (size_t at = 0; at < text.size();)
            {
                if (!isIdentifierChar(text[at]))
                {
                    out.push_back(text[at++]);
                    continue;
                }
                size_t end = identifierEnd(text, at);
                const std::string_view name = text.substr(at, end - at);
                const auto found = at > 0 && text[at - 1] == '.' ? locals.end() : locals.find(name);
                if (found == locals.end())
                    out.append(name);
                else if (text[end] == '.')
                {
                    out.append(name).append(SPLIT_NAME);
                    ++end; // the field's name follows as it is
                }
                else
                {
                    out.resize(out.size() - 4); // "var "
                    for (const StructField &field : *found->second.fields)
                    {
                        if (found->second.used.count(field.name) > 0)
                            out.append("var ").append(name).append(SPLIT_NAME).append(field.name).append(" : ").append(field.type).append("; ");
                    }
                    end = text.find(';', end) + 1;
                }
                at = end;
            }
            return out;
        }

        // The text with each name of the map, but no struct's field, replaced by its value.
        std::string replaceNames(std::string_view text, const std::unordered_map<std::string_view, std::string_view> &names)
        {
            std::string out;
            out.reserve(text.size());
            for (size_t at = 0; at < text.size();)
            {
                if (!isIdentifierChar(text[at]))
                {
                    out.push_back(text[at++]);
                    continue;
                }
                const size_t end = identifierEnd(text, at);
                const std::string_view name = text.substr(at, end - at);
                const auto found = at > 0 && text[at - 1] == '.' ? names.end() : names.find(name);
                out.append(found != names.end() ? found->second : name);
                at = end;
            }
            return out;
        }
    }

    void pruneWgsl(std::string &text)
    {
        std::string out;
        Pruner(text).run(out);
        text = std::move(out);
    }

    void mergeWgslReads(std::string &text)
    {
        constexpr std::string_view OFFSET = " + u32(";
        constexpr std::string_view OFFSET_END = "))/4]";
        std::string out;
        out.reserve(text.size());
        size_t copied = 0;
        for (size_t at = text.find("gPool"); at != std::string::npos; at = text.find("gPool", at + 1))
        {
            // The index, "[(" to ")/4]", on the pool's own line: its last term is the offset, a number.
            const size_t open = identifierEnd(text, at);
            const size_t end = text.find(OFFSET_END, open);
            if (text.compare(open, 2, "[(") != 0 || end == std::string::npos || end > text.find('\n', open))
                continue;
            const size_t digits = text.find_last_not_of("0123456789", end - 1) + 1;
            const size_t offset = digits - std::min(digits, OFFSET.size());
            if (digits == end || end - digits > 9 || offset <= open || text.compare(offset, OFFSET.size(), OFFSET) != 0)
                continue;
            const unsigned long bytes = std::stoul(text.substr(digits, end - digits));
            // Another index or another pool's read before this one's end, or an offset inside a word.
            if (text.find(']', open) != end + OFFSET_END.size() - 1 || text.find("gPool", open) < end || bytes % 4 != 0)
                continue;
            out.append(text, copied, offset - copied);
            out.append(")/4 + " + std::to_string(bytes / 4) + "u]");
            copied = end + OFFSET_END.size();
        }
        out.append(text, copied);
        text = std::move(out);
    }

    void simplifyWgslVariables(std::string &text)
    {
        text = splitLocalStructs(text);
        const std::unordered_set<std::string_view> written = findWrittenNames(text);
        const std::vector<Uniform> uniforms = findUniforms(text);
        std::vector<std::string_view> lines;
        for (size_t start = 0; start < text.size();)
        {
            const size_t end = std::min(text.find('\n', start), text.size() - 1) + 1;
            lines.push_back(std::string_view(text).substr(start, end - start));
            start = end;
        }
        // The uniform each copy copies; empty for a name that is something else in another function.
        std::unordered_map<std::string_view, std::string_view> copies;
        for (std::string_view line : lines)
        {
            const LocalVariable local = parseLocalVariable(line.substr(0, line.find('\n')));
            const auto uniform = std::find_if(uniforms.begin(), uniforms.end(), [&](const Uniform &each)
                                              { return each.name == local.value; });
            const std::string_view copied = uniform != uniforms.end() && written.count(local.name) == 0 ? uniform->name : std::string_view();
            const auto [found, added] = copies.emplace(local.name, copied);
            if (!added && found->second != copied)
                found->second = {};
        }
        for (auto it = copies.begin(); it != copies.end();)
            it = it->second.empty() ? copies.erase(it) : std::next(it);

        std::string out;
        out.reserve(text.size());
        for (std::string_view line : lines)
        {
            const LocalVariable local = parseLocalVariable(line.substr(0, line.find('\n')));
            if (!local.name.empty() && copies.count(local.name) > 0)
                continue;
            const size_t begin = out.size();
            out.append(line);
            if (!local.name.empty() && written.count(local.name) == 0)
                out.replace(out.find("var ", begin), 4, "let ");
        }
        text = copies.empty() ? std::move(out) : replaceNames(out, copies);
    }

    void unwrapWgslUniformPointers(std::string &text)
    {
        const std::unordered_map<std::string_view, std::vector<StructField>> structs = findStructs(text);
        const std::vector<Uniform> uniforms = findUniforms(text);
        std::unordered_map<std::string_view, uint32_t> uses; // of each uniform's type, its definition and its uniforms among them
        for (const Uniform &uniform : uniforms)
            ++uses[uniform.type];
        const std::unordered_map<std::string_view, uint32_t> declared = uses;
        for (size_t at = 0; at < text.size();)
        {
            const size_t end = std::max(identifierEnd(text, at), at + 1);
            const auto found = uses.find(std::string_view(text).substr(at, end - at));
            if (found != uses.end())
                ++found->second;
            at = end;
        }

        // Where the text changes, in its order: a field's type at its declaration, and each read of one.
        std::unordered_map<std::string_view, std::unordered_map<std::string_view, std::string_view>> pointers; // uniform, field: its type
        std::unordered_set<size_t> types;
        for (const Uniform &uniform : uniforms)
        {
            // A type used elsewhere too (a copy, a function's parameter) stays: its fields are read there by other names.
            const auto type = structs.find(uniform.type);
            if (type == structs.end() || uses[uniform.type] != 2 * declared.at(uniform.type) + 1)
                continue;
            for (const StructField &field : type->second)
            {
                const auto pointer = structs.find(field.type);
                if (field.type.compare(0, 7, "GpuPtr_") != 0 || pointer == structs.end() || pointer->second.size() != 1)
                    continue;
                pointers[uniform.name][field.name] = field.type;
                types.insert(static_cast<size_t>(field.type.data() - text.data()));
            }
        }
        if (pointers.empty())
            return;

        std::string out;
        out.reserve(text.size());
        for (size_t at = 0; at < text.size();)
        {
            size_t end = std::max(identifierEnd(text, at), at + 1);
            const std::string_view name = std::string_view(text).substr(at, end - at);
            const auto uniform = at > 0 && text[at - 1] == '.' ? pointers.end() : pointers.find(name);
            if (types.count(at) > 0)
                out.append("vec2<u32>");
            else if (uniform != pointers.end() && end < text.size() && text[end] == '.')
            {
                const size_t fieldEnd = identifierEnd(text, end + 1);
                const auto field = uniform->second.find(std::string_view(text).substr(end + 1, fieldEnd - end - 1));
                if (field != uniform->second.end())
                {
                    out.append(field->second).append("(").append(text, at, fieldEnd - at).append(")");
                    end = fieldEnd;
                }
                else
                    out.append(name);
            }
            else
                out.append(name);
            at = end;
        }
        text = std::move(out);
    }
}
