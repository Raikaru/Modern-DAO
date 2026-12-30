#include "binding.h"
#include "area.h"
#include "CVirtualMachine.h"
#include "ScriptArray.h"
#include "Scripting/VMOpcodes.h"

#include <cstring>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace dao::vita::campaign::detail {
namespace {
namespace op = Scripting::VMOpcode;
namespace aux = Scripting::VMAuxCode;
namespace tag = Scripting::ScriptType;
using Byte = std::uint8_t;
constexpr int maxCells = 4096;
constexpr std::size_t maxText = 16384;
constexpr int effectArray = tag::EngineStructureArray + (tag::Effect - tag::EngineStructure);
constexpr int locationArray = tag::EngineStructureArray + (tag::Location - tag::EngineStructure);

bool supportedArray(int type)
{
    return (type >= tag::IntArray && type <= tag::ResourceArray) ||
           type == effectArray || type == locationArray;
}

void require(bool condition)
{
    if (!condition) throw std::runtime_error("Malformed campaign script");
}
unsigned be16(const Byte *p) { return (unsigned(p[0]) << 8) | p[1]; }
std::int32_t be32(const Byte *p) { return std::int32_t((be16(p) << 16) | be16(p + 2)); }

// Record every instruction, including those in functions never called by
// this event. Accepting a width here does not enable execution of an opcode.
std::size_t width(const Byte *p, std::size_t left)
{
    require(left >= 2 && p[0] && p[0] <= op::SetWaitTimeout);
    switch (p[0]) {
    case op::CopyDownSP: case op::CopyTopSP: case op::CopyDownBP: case op::CopyTopBP:
    case op::Destruct: case op::WriteArray: case op::WriteArrayBP:
    case op::ReadArray: case op::ReadArrayBP: return 8;
    case op::MoveSP: case op::CallSub: case op::Jump: case op::JumpZero: case op::JumpNonZero:
    case op::DecSP: case op::IncSP: case op::DecBP: case op::IncBP: return 6;
    case op::Equal: case op::NotEqual: return p[1] == aux::StructStruct ? 4 : 2;
    case op::StoreState: return 10;
    case op::Const:
        if (p[1] == tag::String || p[1] == tag::Resource) {
            require(left >= 4 && be16(p + 2) <= maxText);
            return 4 + be16(p + 2);
        }
        require(p[1] == tag::Int || p[1] == tag::Float || p[1] == tag::Object);
        return 6;
    case op::Action: return 5;
    default: return 2;
    }
}
} // namespace

void checkAreaCode(const std::vector<Byte> &code)
{
    constexpr std::size_t header = 13;
    require(code.size() > header && code.size() <= (1u << 20));
    require(!std::memcmp(code.data(), "NCS V1.0B", 9) && std::size_t(be32(code.data()+9)) == code.size());
    std::vector<bool> starts(code.size());
    for (std::size_t pc = header; pc < code.size();) {
        starts[pc] = true;
        const auto bytes = width(code.data() + pc, code.size() - pc);
        require(bytes <= code.size() - pc);
        pc += bytes;
    }
    for (std::size_t pc = header; pc < code.size(); pc += width(code.data() + pc, code.size() - pc)) {
        const auto instruction = code[pc];
        if (instruction == op::CallSub || instruction == op::Jump ||
            instruction == op::JumpZero || instruction == op::JumpNonZero) {
            const auto target = std::int64_t(pc) + be32(code.data() + pc + 2);
            require(target >= std::int64_t(header) && target < std::int64_t(code.size()) && starts[target]);
        }
    }
}

std::vector<std::string> referencesOf(const std::vector<Byte> &code)
{
    // Scripts::add already checked all instruction sizes and branches.
    std::vector<std::string> result;
    for (std::size_t pc = 13; pc < code.size();) {
        const auto *p = code.data() + pc;
        const auto bytes = width(p, code.size() - pc);
        if (p[0] == op::Const && p[1] == tag::Resource)
            result.emplace_back(reinterpret_cast<const char *>(p + 4), bytes - 4);
        pc += bytes;
    }
    return result;
}

// Game scripts share hundreds of subroutines. A static expansion of every
// branch is impractical, so check addresses and types on the executed path.
// A nested HANDLEEVENT dispatch cannot read or mutate its caller's cells.
bool checkAreaOperand(const CVirtualMachine &vm, const Byte *p, int floor)
{
    const auto &stack = vm.stack;
    const int top = stack.sp, available = top - floor;
    if (available < 0 || top >= maxCells || vm.returnDepth <= vm.levelBaseDepth) return false;
    const auto opcode = p[0], type = p[1];
    switch (opcode) {
    case op::Const: case op::Jump: case op::SaveBP: case op::Nop: case op::Return:
        return true;
    case op::CallSub: return vm.returnDepth < 127;
    case op::Action: return available >= p[4] && vm.returnDepth < 127;
    case op::ReserveSpace:
        return type == tag::Int || type == tag::Float || type == tag::Object ||
               type == tag::String || type == tag::Resource ||
               (type >= tag::Event && type <= tag::Player) ||
               supportedArray(type);
    case op::ReadArray: case op::ReadArrayBP: case op::WriteArray: case op::WriteArrayBP: {
        const bool write = opcode == op::WriteArray || opcode == op::WriteArrayBP;
        const bool bp = opcode == op::ReadArrayBP || opcode == op::WriteArrayBP;
        const int bytes = be32(p + 2);
        if (available < (write ? 3 : 2) || bytes >= 0 || bytes < -4 * maxCells || bytes % 4 ||
            be16(p + 6) != 4 || stack.tags[top-1] != tag::Int) return false;
        const int index = (bp ? stack.bp : top) + bytes / 4;
        if (index < floor || index >= top - (write ? 2 : 1)) return false;
        const auto array = stack.tags[index];
        if (!supportedArray(array)) return false;
        return !write || stack.tags[top-2] == ScriptArray::ElementType(array);
    }
    case op::RestoreBP:
        return available >= 1 && stack.tags[top - 1] == tag::Int &&
               stack.values[top - 1].i >= 0 && stack.values[top - 1].i < top;
    case op::MoveSP: {
        const int bytes = be32(p + 2);
        return bytes <= 0 && bytes >= -4 * available && bytes % 4 == 0;
    }
    case op::Destruct: {
        // DESTRUCT keeps a field from a structure, including a single
        // component of a script vector. All three operands count bytes.
        const unsigned span = be16(p+2), offset = be16(p+4), retained = be16(p+6);
        return !((span | offset | retained) & 3) && span <= 4u*unsigned(available) &&
               offset + retained <= span;
    }
    case op::CopyTopSP: case op::CopyDownSP: case op::CopyTopBP: case op::CopyDownBP:
    case op::DecSP: case op::IncSP: case op::DecBP: case op::IncBP: {
        const int bytes = be32(p + 2);
        if (bytes >= 0 || bytes < -4 * maxCells || bytes % 4) return false;
        const bool bp = opcode == op::CopyTopBP || opcode == op::CopyDownBP ||
                        opcode == op::DecBP || opcode == op::IncBP;
        const int index = (bp ? stack.bp : top) + bytes / 4;
        if (index < floor || index >= top) return false;
        if (opcode == op::DecSP || opcode == op::IncSP || opcode == op::DecBP || opcode == op::IncBP)
            return type == tag::Int && stack.tags[index] == tag::Int;
        const int span = int(be16(p + 6));
        if (span == 0 || span % 4 || index + span / 4 > top) return false;
        if (opcode == op::CopyTopSP || opcode == op::CopyTopBP) return top + span / 4 < maxCells;
        return index + span / 4 <= top - span / 4;
    }
    case op::JumpZero: case op::JumpNonZero: case op::LogNot: case op::Neg: case op::BitNot:
        return available >= 1;
    case op::Equal: case op::NotEqual: {
        if (available < 2 || type == aux::StructStruct) return false;
        const auto a = stack.tags[top-1], b = stack.tags[top-2];
        // The original VM compares both string and resource cells as
        // ECString pointers. Neither may alias a non-text operand.
        if (type == aux::StringString)
            return (a == tag::String || a == tag::Resource) &&
                   (b == tag::String || b == tag::Resource);
        return a == b;
    }
    case op::Add:
        if (type == aux::StringString) {
            return available >= 2 && stack.tags[top-1] == tag::String && stack.tags[top-2] == tag::String &&
                   stack.values[top-1].str->size() + stack.values[top-2].str->size() <= maxText;
        }
        [[fallthrough]];
    case op::Sub: case op::Mul: case op::LogAnd: case op::LogOr: case op::BitAnd:
    case op::BitOr: case op::BitXor: case op::GreaterEqual: case op::Greater:
    case op::Less: case op::LessEqual:
        return available >= 2 && (type == aux::IntInt || type == aux::FloatFloat ||
                                  type == aux::IntFloat || type == aux::FloatInt);
    case op::Div: case op::Mod: {
        if (opcode == op::Div && available >= 2 && (type == aux::FloatFloat ||
            type == aux::IntFloat || type == aux::FloatInt)) {
            const bool numeratorInt = type == aux::IntFloat, denominatorInt = type == aux::FloatInt;
            if (stack.tags[top-2] != (numeratorInt ? tag::Int : tag::Float) ||
                stack.tags[top-1] != (denominatorInt ? tag::Int : tag::Float)) return false;
            const float a = numeratorInt ? float(stack.values[top-2].i) : stack.values[top-2].f;
            const float b = denominatorInt ? float(stack.values[top-1].i) : stack.values[top-1].f;
            return b != 0.f && std::isfinite(a) && std::isfinite(b) &&
                   std::abs(double(a) / b) <= std::numeric_limits<float>::max();
        }
        if (available < 2 || type != aux::IntInt || stack.tags[top-1] != tag::Int ||
            stack.tags[top-2] != tag::Int) return false;
        // The shared VM uses C++ signed division and remainder. The quotient
        // must be representable even for a remainder-only operation.
        const int divisor = stack.values[top-1].i;
        return divisor && !(divisor == -1 && stack.values[top-2].i == std::numeric_limits<int>::min());
    }
    case op::ShiftLeft: case op::ShiftRight: case op::UShiftRight: {
        if (available < 2 || type != aux::IntInt || stack.tags[top-1] != tag::Int ||
            stack.tags[top-2] != tag::Int) return false;
        const auto value = stack.values[top-2].i;
        const auto amount = unsigned(stack.values[top-1].i);
        if (amount >= 32) return false;
        if (opcode == op::ShiftLeft)
            return value >= 0 && unsigned(value) <= (std::numeric_limits<unsigned>::max() >> amount);
        // Signed right shift rounds negative values toward zero by
        // negating the operand on each side of the shift.
        return opcode != op::ShiftRight || value != std::numeric_limits<int>::min();
    }
    default: return false;
    }
}
} // namespace dao::vita::campaign::detail

namespace dao::vita::campaign {
std::vector<std::string> Scripts::references(std::string name) const
{
    return detail::referencesOf(find(std::move(name)));
}
} // namespace dao::vita::campaign
