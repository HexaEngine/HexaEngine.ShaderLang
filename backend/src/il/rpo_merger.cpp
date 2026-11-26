#include "il/rpo_merger.hpp"

namespace HXSL
{
	namespace Backend
	{
		void RPOMerger::VisitClose(size_t index, BasicBlock& node, EmptyCFGContext& context)
		{
			blocksSorted.push_back(&node);
		}

		void RPOMerger::Merge(BumpAllocator& allocator, ILMetadata& srcMetadata, ILMetadata& dstMetadata, ILContainer& container, JumpTable& jumpTable)
		{
			blocksSorted.clear();
			TraverseDFS();

			std::reverse(blocksSorted.begin(), blocksSorted.end());
			
			// Note: This assumes SSA form has already been deconstructed.
			// The variable mapping performs two tasks:
			// 1. Compacts variable IDs for better memory efficiency
			// 2. Strips orphan metadata (e.g., dead types from optimizer-removed variables)
			// This ensures the final metadata contains only actively used definitions.

			container.clear();
			dense_map<ILVarId, ILVarId> varMap;
			size_t firstUnboundBlock = 0;
			for (size_t i = 0; i < blocksSorted.size(); ++i)
			{
				auto* block = blocksSorted[i];
				auto& instructions = block->GetInstructions();
				const auto& successors = block->GetSuccessors();
				auto next = i + 1 < blocksSorted.size() ? blocksSorted[i + 1] : nullptr;
				auto terminal = instructions.empty() ? nullptr : dyn_cast<JumpInstr>(&instructions.back());
				auto fallthrough = successors.empty() ? size_t(-1) : successors.front();
				bool invertBranch = false;
				bool omitJump = false;
				if (terminal)
				{
					auto target = terminal->GetLabel()->label.value;
					omitJump = terminal->IsOp(OpCode_Jump) && next && next->GetId() == target;
					if ((terminal->IsOp(OpCode_JumpZero) || terminal->IsOp(OpCode_JumpNotZero)) && successors.size() == 2)
					{
						fallthrough = fallthrough == target ? successors.back() : fallthrough;
						invertBranch = next && next->GetId() == target;
					}
				}

				Instruction* firstInstr = nullptr;
				for (auto& instr : instructions)
				{
					if (&instr == terminal && omitJump) continue;

					auto* clonedInstr = instr.Clone(allocator);
					clonedInstr->SetParent(nullptr);
					if (&instr == terminal && invertBranch)
					{
						auto jump = cast<JumpInstr>(clonedInstr);
						auto opcode = jump->IsOp(OpCode_JumpZero) ? OpCode_JumpNotZero : OpCode_JumpZero;
						jump->OverwriteOpCode(opcode);
						jump->GetLabel()->label = ILLabel(fallthrough);
						fallthrough = next->GetId();
					}
					if (!firstInstr)
					{
						firstInstr = clonedInstr;
					}

					if (auto resultInstr = dyn_cast<ResultInstr>(clonedInstr))
					{
						auto oldVarId = resultInstr->GetResult();
						auto it = varMap.find(oldVarId);
						if (it != varMap.end())
						{
							resultInstr->SetResult(it->second);
						}
						else
						{
							auto& newVar = dstMetadata.CloneVar(oldVarId, srcMetadata.GetVar(oldVarId));
							auto newVarId = newVar.id;
							varMap.insert({ oldVarId, newVarId });
							resultInstr->SetResult(newVarId);
						}
					}

					if (auto callInstr = dyn_cast<CallInstr>(clonedInstr))
					{
						auto func = callInstr->GetFunction();
						auto newFunc = dstMetadata.RegFunc(func->funcId->func);
						func->funcId = newFunc;
						newFunc->callSites.push_back(callInstr);
					}

					for (auto& operand : clonedInstr->GetOperands())
					{
						if (auto var = dyn_cast<Variable>(operand))
						{
							auto it = varMap.find(var->varId);
							HXSL_ASSERT(it != varMap.end(), "Variable is not mapped! This should never happen.");
							var->varId = it->second;
						}
						else
						{
							dstMetadata.RemapTypeOperand(operand);
						}
					}

					container.append_move(clonedInstr);
				}
				// A physical fallthrough in the blob must agree with the CFG edge.
				if (!successors.empty() && block->GetType() != ControlFlowType_Unconditional)
				{
					if (!next || next->GetId() != fallthrough || !firstInstr)
					{
						auto* label = allocator.Alloc<Label>(ILLabel(fallthrough));
						auto* jump = allocator.Alloc<JumpInstr>(allocator, OpCode_Jump, label);
						container.append_move(jump);
						if (!firstInstr) firstInstr = jump;
					}
				}
				else if (!firstInstr && !omitJump)
				{
					firstInstr = allocator.Alloc<ReturnInstr>(allocator);
					container.append_move(firstInstr);
				}
				if (firstInstr)
				{
					// Jump-only blocks omitted above share this instruction's location.
					for (; firstUnboundBlock <= i; ++firstUnboundBlock)
					{
						jumpTable.SetLocation(ILLabel(blocksSorted[firstUnboundBlock]->GetId()), firstInstr);
					}
				}
			}
		}
	}
}
