#pragma once

#include "area.h"
#include "Scripting/VMOpcodes.h"
#include <cstring>

namespace dao::vita::campaign::test {
// Minimal emitter for original test programs. Commands consume arguments in
// reverse push order. No installation or saved game is needed for the tests.
class Program {
    using Byte = std::uint8_t;
    std::vector<Byte> data{'N','C','S',' ','V','1','.','0','B',0,0,0,0};

    void word(unsigned value, unsigned bytes)
    {
        while (bytes) data.push_back(Byte(value >> (8*--bytes)));
    }
public:
    Program &op(Byte code, Byte subtype)
    {
        data.insert(data.end(),{code,subtype});
        return *this;
    }
    Program &readIndex(int index)
    {
        integer(index);
        op(Scripting::VMOpcode::ReadArray,0);
        word(unsigned(-8),4);
        word(4,2);
        return *this;
    }
    Program &writeIndex(int index)
    {
        integer(index);
        op(Scripting::VMOpcode::WriteArray,1);
        word(unsigned(-12),4);
        word(4,2);
        op(Scripting::VMOpcode::MoveSP,0);
        word(unsigned(-4),4);
        return *this;
    }
    Program &integer(int value)
    {
        data.insert(data.end(), {Scripting::VMOpcode::Const, Scripting::ScriptType::Int});
        word(unsigned(value),4);
        return *this;
    }
    Program &self(bool valid = true)
    {
        data.insert(data.end(), {Scripting::VMOpcode::Const, Scripting::ScriptType::Object});
        word(!valid,4);
        return *this;
    }
    Program &scalar(float value)
    {
        data.insert(data.end(), {Scripting::VMOpcode::Const, Scripting::ScriptType::Float});
        unsigned bits;
        std::memcpy(&bits,&value,sizeof(bits));
        word(bits,4);
        return *this;
    }
    Program &text(std::string_view value, bool resource = false)
    {
        if (value.size() > 65535) throw std::runtime_error("Oversized test string");
        const auto type = resource ? Scripting::ScriptType::Resource : Scripting::ScriptType::String;
        data.insert(data.end(), {Scripting::VMOpcode::Const,Byte(type)});
        word(unsigned(value.size()),2);
        data.insert(data.end(),value.begin(),value.end());
        return *this;
    }
    Program &call(unsigned command, Byte argc)
    {
        data.insert(data.end(), {Scripting::VMOpcode::Action,0});
        word(command,2);
        data.push_back(argc);
        return *this;
    }
    Program &record(std::string_view name)
    {
        return text(name).self().call(64,3);
    }
    Program &eventArg(int i)
    {
        return integer(i).call(108,0).call(117,2);
    }
    std::vector<Byte> bytes() const
    {
        auto code = data;
        code.insert(code.end(),{Scripting::VMOpcode::Return,0});
        for (unsigned i=0; i<4; ++i) code[12-i] = Byte(code.size() >> (8*i));
        return code;
    }
    AreaEffects run(const AreaContext &input, const AreaEvent &event = {1,2}) const
    {
        Scripts rules;
        rules.add(input.handler,bytes());
        return rules.dispatch(input,event);
    }
};
} // namespace dao::vita::campaign::test
