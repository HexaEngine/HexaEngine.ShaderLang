#ifndef IL_INTERPRETER_HPP
#define IL_INTERPRETER_HPP

#include "pch/il.hpp"
#include "il/il_helper.hpp"
#include "il/il_text.hpp"

namespace HXSL::Backend
{
    struct InterpretationLimits
    {
        size_t remainingInstructions;
        size_t maxCallDepth;
    };

    class ILInterpreter
    {
        struct StackFrame
        {
            const ILCodeBlob& blob;
            const std::vector<Number>& parameters;
            std::vector<Number> registers;
            std::vector<Number> temporaries;

            StackFrame(const ILCodeBlob& blob, const std::vector<Number>& parameters)
                : blob(blob), parameters(parameters), registers(blob.GetMetadata().variables.size()),
                  temporaries(blob.GetMetadata().tempVariables.size())
            {
            }

            Number& Register(ILVarId id)
            {
                return (id.temp() ? temporaries : registers).at(id.id());
            }

            Number Read(const Operand* operand)
            {
                if (auto* constant = dyn_cast<Constant>(operand))
                {
                    return constant->imm();
                }
                if (auto* variable = dyn_cast<Variable>(operand))
                {
                    auto value = Register(variable->varId);
                    if (value.Kind != NumberType_Unknown) return value;
                    throw std::runtime_error("Read from an uninitialized IL register.");
                }
                throw std::runtime_error("Expected a scalar IL operand.");
            }

            Number Convert(ILVarId id, const Number& value) const
            {
                auto type = blob.GetMetadata().GetVar(id).typeId;
                auto* primitive = type ? dyn_cast<PrimitiveLayout>(type->def) : nullptr;
                if (!primitive || primitive->GetClass() != PrimitiveClass_Scalar)
                {
                    throw std::runtime_error("Expected a scalar IL type.");
                }
                if (primitive->GetKind() == PrimitiveKind_Bool)
                {
                    return Number(value.ToBool());
                }
                auto result = Cast(value, type);
                if (result.Kind == NumberType_Unknown)
                {
                    throw std::runtime_error("Unsupported scalar IL type.");
                }
                return result;
            }
        };

        static const Instruction* JumpTarget(const ILCodeBlob& blob, const JumpInstr& jump)
        {
            auto* target = blob.GetJumpTable().locations.at(jump.GetLabel()->label.value);
            if (!target)
            {
                throw std::runtime_error("Invalid jump target.");
            }
            return target;
        }

        Number Run(const ILCodeBlob& blob, const std::vector<Number>& parameters, bool& discarded,
                   InterpretationLimits* limits, size_t depth)
        {
            if (limits && depth >= limits->maxCallDepth)
            {
                throw std::runtime_error("Interpreter call depth limit exceeded.");
            }
            StackFrame frame(blob, parameters);
            const auto& instructions = blob.GetInstructions();
            auto* instr = instructions.empty() ? nullptr : &*instructions.begin();
            while (instr)
            {
                if (limits)
                {
                    if (limits->remainingInstructions == 0)
                    {
                        throw std::runtime_error("Interpreter instruction limit exceeded.");
                    }
                    --limits->remainingInstructions;
                }
                const Instruction* next = instr->GetNext();
                switch (instr->GetOpCode())
                {
                case OpCode_Return:
                {
                    auto* value = cast<ReturnInstr>(instr)->GetReturnValue();
                    return value ? frame.Read(value) : Number();
                }
                case OpCode_Discard:
                    discarded = true;
                    return {};
                case OpCode_Jump:
                    next = JumpTarget(blob, *cast<JumpInstr>(instr));
                    break;
                case OpCode_JumpZero:
                case OpCode_JumpNotZero:
                {
                    auto& jump = *cast<JumpInstr>(instr);
                    if (frame.Read(jump.GetCondition()).ToBool() == jump.IsOp(OpCode_JumpNotZero))
                    {
                        next = JumpTarget(blob, jump);
                    }
                    break;
                }
                case OpCode_Call:
                {
                    auto& call = *cast<CallInstr>(instr);
                    auto* function = call.GetFunction()->funcId->func;
                    auto* body = function->GetCodeBlob();
                    if (!body)
                    {
                        throw std::runtime_error("Call target has no IL body: " + function->ToString());
                    }
                    std::vector<Number> arguments;
                    arguments.reserve(call.GetArgumentCount());
                    for (size_t i = 0; i < call.GetArgumentCount(); ++i)
                    {
                        arguments.push_back(frame.Read(call.GetArgument(i)));
                    }
                    auto result = Run(*body, arguments, discarded, limits, depth + 1);
                    if (discarded) return {};
                    if (call.GetResult() != INVALID_VARIABLE)
                    {
                        frame.Register(call.GetResult()) = result;
                    }
                    break;
                }
                default:
                    ExecuteInstruction(frame, *instr);
                    break;
                }
                instr = next;
            }
            return {};
        }

        static void ExecuteInstruction(StackFrame& frame, const Instruction& instr)
        {
            auto opcode = instr.GetOpCode();
            if (auto* binary = dyn_cast<BinaryInstr>(&instr); binary && IsBinary(opcode))
            {
                auto lhs = frame.Read(binary->GetLHS());
                auto rhs = frame.Read(binary->GetRHS());
                frame.Register(binary->GetResult()) = FoldImm(lhs, rhs, opcode);
                return;
            }

            switch (opcode)
            {
            case OpCode_Noop:
                break;
            case OpCode_Move:
            {
                auto& move = *cast<MoveInstr>(&instr);
                frame.Register(move.GetResult()) = frame.Read(move.GetSource());
                break;
            }
            case OpCode_LoadParam:
            {
                auto& load = *cast<LoadParamInstr>(&instr);
                auto id = load.GetResult();
                frame.Register(id) = frame.Convert(id, frame.parameters.at(load.GetParamIdx()));
                break;
            }
            case OpCode_Load:
            {
                auto& load = *cast<LoadInstr>(&instr);
                frame.Register(load.GetResult()) = frame.Read(load.GetOperand(0));
                break;
            }
            case OpCode_Store:
            {
                auto& store = *cast<StoreInstr>(&instr);
                frame.Register(cast<Variable>(store.GetDestination())->varId) = frame.Read(store.GetSource());
                break;
            }
            case OpCode_Zero:
            case OpCode_Cast:
            {
                auto& unary = *cast<UnaryInstr>(&instr);
                auto id = unary.GetResult();
                auto value = opcode == OpCode_Zero ? Number(0) : frame.Read(unary.GetOperand());
                frame.Register(id) = frame.Convert(id, value);
                break;
            }
            case OpCode_LogicalNot:
            case OpCode_BitwiseNot:
            case OpCode_Negate:
            case OpCode_Increment:
            case OpCode_Decrement:
            {
                auto& unary = *cast<UnaryInstr>(&instr);
                auto value = frame.Read(unary.GetOperand());
                auto id = unary.GetResult();
                if (opcode == OpCode_Increment || opcode == OpCode_Decrement)
                {
                    auto one = frame.Convert(id, Number(1));
                    frame.Register(id) = opcode == OpCode_Increment ? value + one : value - one;
                }
                else
                {
                    frame.Register(id) = FoldImm(value, {}, opcode);
                }
                break;
            }
            default:
                throw std::runtime_error("Unsupported IL opcode: " + OpCodeToString(opcode));
            }
        }

    public:
        Number Execute(const ILCodeBlob* blob, const std::vector<Number>& params = {},
                       InterpretationLimits* limits = nullptr)
        {
            if (!blob)
            {
                throw std::invalid_argument("No IL body to execute.");
            }
            bool discarded = false;
            return Run(*blob, params, discarded, limits, 0);
        }
    };
}

#endif
