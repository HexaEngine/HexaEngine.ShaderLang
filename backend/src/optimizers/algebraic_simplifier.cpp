#include "optimizers/algebraic_simplifier.hpp"
#include "il/il_helper.hpp"

namespace HXSL
{
    namespace Backend
    {
        DEFINE_IMM_COMP(IsZero, 0);

        DEFINE_IMM_COMP(IsOne, 1);

        static void ConvertToMove(ResultInstr& instr, Operand* left)
        {
            auto block = instr.GetParent();
            block->ReplaceInstrO<MoveInstr>(&instr, instr.GetResult(), left);
        }

        static void ConvertMoveRight(BinaryInstr& instr)
        {
            ConvertToMove(instr, instr.GetRHS());
        }

        static void ConvertMoveLeft(BinaryInstr& instr)
        {
            ConvertToMove(instr, instr.GetLHS());
        }

        static void ConvertMoveImm(ILContext* context, ResultInstr& instr, const Number& num)
        {
            ConvertToMove(instr, context->MakeConstant(Cast(instr, instr.GetResult(), num)));
        }

        static void ConvertMoveZero(ILContext* context, ResultInstr& instr)
        {
            ConvertMoveImm(context, instr, Number(0));
        }


    OptimizerPassResult AlgebraicSimplifier::Run()
    {
        ClearState();
        Traverse();
        FinishBranchPruning();
        return HasChanged() ? OptimizerPassResult_Rerun : OptimizerPassResult_None;
    }

    void AlgebraicSimplifier::Visit(size_t index, BasicBlock& node, EmptyCFGContext& ctx)
    {
        for (auto& instr : node)
        {
            switch (instr.GetOpCode())
            {
            case OpCode_Multiply:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()) || IsZero(in.GetRHS()))
                {
                    ConvertMoveZero(context, in); MarkChanged();
                }

                if (IsOne(in.GetLHS()))
                {
                    ConvertMoveRight(in); MarkChanged();
                }

                if (IsOne(in.GetRHS()))
                {
                    ConvertMoveLeft(in); MarkChanged();
                }
            }
            break;
            case OpCode_Divide:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()))
                {
                    ConvertMoveZero(context, in); MarkChanged();
                }
                if (IsZero(in.GetRHS()))
                {
                    // TODO: add warning or error.
                    //instr.opcode = OpCode_Move;
                    //instr.GetRHS() = {};
                    MarkChanged();
                }

                if (IsOne(in.GetRHS()))
                {
                    ConvertMoveLeft(in); MarkChanged();
                }

                if (in.GetLHS() == in.GetRHS())
                {
                    ConvertMoveImm(context, in, Number(1)); MarkChanged();
                }
            }
            break;
            case OpCode_Subtract:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()))
                {
                    ConvertMoveRight(in); MarkChanged();
                }
                if (IsZero(in.GetRHS()))
                {
                    ConvertMoveLeft(in); MarkChanged();
                }
                if (in.GetLHS() == in.GetRHS())
                {
                    ConvertMoveZero(context, in); MarkChanged();
                }
            }
            break;
            case OpCode_Add:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()))
                {
                    ConvertMoveRight(in); MarkChanged();
                }
                else if (IsZero(in.GetRHS()))
                {
                    ConvertMoveLeft(in); MarkChanged();
                }
                else if (equals(in.GetLHS(), in.GetRHS()))
                {
					in.OverwriteOpCode(OpCode_Multiply);
					in.GetRHS() = context->MakeConstant(Cast(in, in.GetResult(), Number(2)));
					MarkChanged();
                }
            }
            break;
                case OpCode_Modulus:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetLHS()))
                    {
                        ConvertMoveZero(context, in); MarkChanged();
                    }
                }
                break;
                case OpCode_BitwiseAnd:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetRHS()))
                    {
                        ConvertMoveZero(context, in); MarkChanged();
                    }
                }
                break;
                case OpCode_BitwiseOr:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetRHS()))
                    {
                        ConvertMoveLeft(in); MarkChanged();
                    }
                }
                break;
                case OpCode_BitwiseXor:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetRHS()))
                    {
                        ConvertMoveLeft(in); MarkChanged();
                    }

                    if (in.GetLHS() == in.GetRHS())
                    {
                        ConvertMoveZero(context, in); MarkChanged();
                    }
                }
                break;
                case OpCode_JumpZero:
                case OpCode_JumpNotZero:
                {
                    auto& jump = *cast<JumpInstr>(&instr);
                    auto* condition = dyn_cast<Constant>(jump.GetCondition());
                    if (!condition) break;

                    auto target = jump.GetLabel()->label.value;
                    const auto& successors = node.GetSuccessors();
                    auto targetEdge = std::find(successors.begin(), successors.end(), target);
                    if (targetEdge == successors.end() || successors.size() > 2) break;

                    auto surviving = target;
                    if (successors.size() == 2)
                    {
                        auto fallthrough = successors[0] == target ? successors[1] : successors[0];
                        bool taken = condition->imm().ToBool() == jump.IsOp(OpCode_JumpNotZero);
                        surviving = taken ? target : fallthrough;
                        cfg.Unlink(index, taken ? fallthrough : target);
                    }

                    node.ReplaceInstrNO<JumpInstr>(&jump, OpCode_Jump, ILLabel(surviving));
                    node.SetType(ControlFlowType_Unconditional);
                    MarkChanged();
                    MarkBranchPruned();
                    return;
                }
                case OpCode_AndAnd:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    auto immR = dyn_cast<Constant>(in.GetRHS());
                    if (!immR) break;
                    if (immR->imm().ToBool())
                    {
                        ConvertMoveLeft(in); MarkChanged();
                    }
                    else
                    {
                        ConvertMoveZero(context, in); MarkChanged();
                    }
                }
                break;
                case OpCode_OrOr:
                {
                }
                break;
                default:
                    break;
                }
            }
        }
    }
}
