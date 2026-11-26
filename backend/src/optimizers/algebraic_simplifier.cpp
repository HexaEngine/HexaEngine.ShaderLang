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
        changed = false;
        prunedBranch = false;
        Traverse();
        if (prunedBranch)
        {
            RemoveUnreachableBlocks();
            cfg.RebuildDomTree();
        }
        return changed ? OptimizerPassResult_Rerun : OptimizerPassResult_None;
    }

    void AlgebraicSimplifier::RemoveUnreachableBlocks()
    {
        std::vector<bool> reachable(cfg.size(), false);
        std::vector<size_t> pending{ 0 };
        reachable[0] = true;
        while (!pending.empty())
        {
            auto id = pending.back();
            pending.pop_back();
            for (auto successor : cfg.GetNode(id)->GetSuccessors())
            {
                if (reachable[successor]) continue;
                reachable[successor] = true;
                pending.push_back(successor);
            }
        }

        for (size_t id = 0; id < reachable.size(); ++id)
        {
            if (reachable[id]) continue;
            auto& block = *cfg.GetNode(id);
            while (!block.IsSuccessorsEmpty())
            {
                cfg.Unlink(id, block.GetSuccessors().back());
            }
        }

        // Remove in descending order since RemoveNode moves the last block into the gap.
        for (size_t id = reachable.size(); id-- > 0;)
        {
            if (reachable[id]) continue;
            for (auto& instr : *cfg.GetNode(id))
            {
                if (auto* phi = dyn_cast<PhiInstr>(&instr))
                {
                    std::erase(metadata.phiNodes, phi);
                }
                if (auto* call = dyn_cast<CallInstr>(&instr))
                {
                    std::erase(call->GetFunction()->funcId->callSites, call);
                }
            }
            cfg.RemoveNode(id);
        }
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
                    ConvertMoveZero(context, in); changed = true;
                }

                if (IsOne(in.GetLHS()))
                {
                    ConvertMoveRight(in); changed = true;
                }

                if (IsOne(in.GetRHS()))
                {
                    ConvertMoveLeft(in); changed = true;
                }
            }
            break;
            case OpCode_Divide:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()))
                {
                    ConvertMoveZero(context, in); changed = true;
                }
                if (IsZero(in.GetRHS()))
                {
                    // TODO: add warning or error.
                    //instr.opcode = OpCode_Move;
                    //instr.GetRHS() = {};
                    changed = true;
                }

                if (IsOne(in.GetRHS()))
                {
                    ConvertMoveLeft(in); changed = true;
                }

                if (in.GetLHS() == in.GetRHS())
                {
                    ConvertMoveImm(context, in, Number(1)); changed = true;
                }
            }
            break;
            case OpCode_Subtract:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()))
                {
                    ConvertMoveRight(in); changed = true;
                }
                if (IsZero(in.GetRHS()))
                {
                    ConvertMoveLeft(in); changed = true;
                }
                if (in.GetLHS() == in.GetRHS())
                {
                    ConvertMoveZero(context, in); changed = true;
                }
            }
            break;
            case OpCode_Add:
            {
                auto& in = *cast<BinaryInstr>(&instr);
                if (IsZero(in.GetLHS()))
                {
                    ConvertMoveRight(in); changed = true;
                }
                else if (IsZero(in.GetRHS()))
                {
                    ConvertMoveLeft(in); changed = true;
                }
                else if (equals(in.GetLHS(), in.GetRHS()))
                {
					in.OverwriteOpCode(OpCode_Multiply);
					in.GetRHS() = context->MakeConstant(Cast(in, in.GetResult(), Number(2)));
					changed = true;
                }
            }
            break;
                case OpCode_Modulus:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetLHS()))
                    {
                        ConvertMoveZero(context, in); changed = true;
                    }
                }
                break;
                case OpCode_BitwiseAnd:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetRHS()))
                    {
                        ConvertMoveZero(context, in); changed = true;
                    }
                }
                break;
                case OpCode_BitwiseOr:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetRHS()))
                    {
                        ConvertMoveLeft(in); changed = true;
                    }
                }
                break;
                case OpCode_BitwiseXor:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    if (IsZero(in.GetRHS()))
                    {
                        ConvertMoveLeft(in); changed = true;
                    }

                    if (in.GetLHS() == in.GetRHS())
                    {
                        ConvertMoveZero(context, in); changed = true;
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
                    changed = true;
                    prunedBranch = true;
                    return;
                }
                case OpCode_AndAnd:
                {
                    auto& in = *cast<BinaryInstr>(&instr);
                    auto immR = dyn_cast<Constant>(in.GetRHS());
                    if (!immR) break;
                    if (immR->imm().ToBool())
                    {
                        ConvertMoveLeft(in); changed = true;
                    }
                    else
                    {
                        ConvertMoveZero(context, in); changed = true;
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