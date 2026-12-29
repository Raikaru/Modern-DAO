#include "binding.h"
#include "Scripting/VMOpcodes.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace dao::vita::campaign {
namespace {
using namespace Scripting;
using Byte = std::uint8_t;
using Bytes = std::vector<Byte>;
namespace op = VMOpcode;
namespace tag = ScriptType;

void require(bool condition)
{
    if (!condition) throw std::runtime_error("Invalid or unsupported item rule");
}
unsigned be16(const Byte *p) { return (unsigned(p[0]) << 8) | p[1]; }
std::int32_t be32(const Byte *p) { return std::int32_t((be16(p) << 16) | be16(p + 2)); }

struct Signature { Byte arguments, result; };
Signature signature(unsigned id)
{
    switch (id) {
    case CurrentEvent: return {0, tag::Event};
    case CurrentScriptName: return {0, tag::String};
    case GetHero: return {0, tag::Object};
    case EventObject: return {2, tag::Object};
    case ToString: case GetTag: return {1, tag::String};
    case GetRace: case FollowerState: case IsHero: case IsFollower:
    case FloatToInt: return {1, tag::Int};
    case HasAbility: return {2, tag::Int};
    case CreatureProperty: return {3, tag::Float};
    case SetCanUseItem: return {2, 0};
    default: throw std::runtime_error("Unimplemented item script command");
    }
}

// Check the instruction boundaries first. The shared VM assumes trusted PC
// bytecode, so callers must not pass arbitrary NCS files directly into it.
size_t width(const Byte *p, size_t available)
{
    require(available >= 2);
    const auto type = p[1];
    switch (p[0]) {
    case op::Action:
        require(available >= 5 && signature(be16(p + 2)).arguments == p[4]);
        return 5;
    case op::Const:
        if (type == tag::String) {
            require(available >= 4);
            const size_t n = be16(p + 2);
            require(n < 32768 && n <= available - 4);
            for (size_t i = 0; i < n; ++i) require(p[4 + i] > 0 && p[4 + i] < 128);
            return 4 + n;
        }
        require(type == tag::Int || type == tag::Object);
        return 6;
    case op::ReserveSpace:
        require(type == tag::Event || type == tag::Object || type == tag::Int);
        return 2;
    case op::CopyDownSP: case op::CopyTopSP: return 8;
    case op::MoveSP: case op::Jump: case op::CallSub: case op::JumpZero: return 6;
    case op::Equal: case op::NotEqual:
        require(type == VMAuxCode::IntInt || type == VMAuxCode::StringString);
        return 2;
    case op::Add: require(type == VMAuxCode::StringString); return 2;
    case op::LogOr: require(type == VMAuxCode::IntInt); return 2;
    case op::Nop: case op::Return: return 2;
    default: throw std::runtime_error("Unimplemented item script opcode");
    }
}

// Follow both conditional paths with type tags only. Reject invalid stack
// ranges and misaligned control transfers before dispatching an event. These
// scripts have no loops or coroutines. Bound analysis of unexpected input.
void check(const Byte *code, size_t size)
{
    std::vector<Byte> widths(size);
    for (size_t at = 0; at < size;) {
        const size_t bytes = width(code + at, size - at);
        require(bytes <= size - at);
        widths[at] = 1;
        at += bytes;
    }
    struct Path { size_t at{}; Bytes tags; std::vector<size_t> calls; };
    std::vector<Path> pending(1);
    unsigned work = 0;
    while (!pending.empty()) {
        auto path = std::move(pending.back());
        pending.pop_back();
        auto &stack = path.tags;
        auto pop = [&](size_t n) {
            require(stack.size() >= n);
            stack.resize(stack.size() - n);
        };
        for (;;) {
            require(path.at < size && widths[path.at] && ++work < 0x20000 &&
                    stack.size() <= 256 && path.calls.size() < 127 && pending.size() < 128);
            const auto *p = code + path.at;
            const auto next = path.at + width(p, size - path.at);
            if (p[0] == op::Return && path.calls.empty()) {
                require(stack.empty());
                break;
            }
            switch (p[0]) {
            case op::ReserveSpace: case op::Const: stack.push_back(p[1]); break;
            case op::Action: {
                const auto sig = signature(be16(p + 2));
                pop(sig.arguments); // The campaign stack accessors check argument types.
                if (sig.result) stack.push_back(sig.result);
                break;
            }
            case op::MoveSP:
            case op::CopyTopSP:
            case op::CopyDownSP: {
                const auto distance = -std::int64_t(be32(p + 2));
                require(distance >= 0 && distance % 4 == 0 && size_t(distance / 4) <= stack.size());
                const auto cells = size_t(distance / 4);
                if (p[0] == op::MoveSP) { pop(cells); break; }
                const unsigned bytes = be16(p + 6);
                require(bytes && bytes < 32768 && bytes % 4 == 0 && bytes / 4 <= cells);
                const size_t n = bytes / 4, index = stack.size() - cells;
                if (p[0] == op::CopyTopSP) {
                    for (size_t i = 0; i < n; ++i) stack.push_back(stack[index + i]);
                } else {
                    require(cells >= 2 * n);
                    std::copy_n(stack.end() - n, n, stack.begin() + index);
                }
                break;
            }
            case op::CallSub: case op::Jump: case op::JumpZero: {
                const auto target = std::int64_t(path.at) + be32(p + 2);
                require(target >= 0 && size_t(target) < size && widths[target]);
                if (p[0] == op::JumpZero) {
                    pop(1);
                    pending.push_back({size_t(target), stack, path.calls});
                    break;
                }
                if (p[0] == op::CallSub) path.calls.push_back(next);
                path.at = size_t(target);
                continue;
            }
            case op::Return:
                path.at = path.calls.back();
                path.calls.pop_back();
                continue;
            case op::Equal: case op::NotEqual: case op::Add: case op::LogOr: {
                const auto expected = p[1] == VMAuxCode::StringString ? tag::String : tag::Int;
                require(stack.size() >= 2 && stack.back() == expected && stack[stack.size() - 2] == expected);
                pop(2);
                stack.push_back(p[0] == op::Add ? tag::String : tag::Int);
                break;
            }
            case op::Nop: break;
            }
            path.at = next;
        }
    }
}
} // namespace

ItemScript::ItemScript(std::string name, Bytes ncs)
    : name_(std::move(name)), program_(std::move(ncs))
{
    require(!name_.empty() && name_.size() <= 28);
    for (char ch : name_)
        require((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_');
    constexpr size_t header = 13;
    require(program_.size() > header && program_.size() <= (256u << 10));
    const Byte *data = program_.data();
    require(!std::memcmp(data, "NCS V1.0B", 9) && size_t(be32(data + 9)) == program_.size());
    check(data + header, program_.size() - header);
}
} // namespace dao::vita::campaign
