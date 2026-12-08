#include "logging/compiler_output.hpp"
#include "optimizers/function_inliner.hpp"
#include "il/func_call_graph.hpp"
#include "il/dag_graph.hpp"

namespace HXSL
{
	namespace Backend
	{
		using instr_iterator = BasicBlock::instr_iterator;

		void FunctionInliner::InlineContext::PrepareBlockMapping()
		{
			if (!multiBlockMode)
			{
				return;
			}

			auto* caller = this->caller->GetContext();
			auto* callee = this->callee->GetContext();
			auto& callerCFG = caller->GetCFG();
			auto& calleeCFG = callee->GetCFG();
			auto& calleeBlocks = calleeCFG.GetNodes();
			if (!calleeUses.initialized && isa<ReturnInstr>(callSite->GetNext()))
			{
				calleeUses.initialized = true;
				auto& uses = calleeUses.values;
				for (const auto& block : calleeBlocks)
				{
					for (const auto& instr : *block)
					{
						for (auto operand : instr.GetOperands())
						{
							if (auto var = dyn_cast<Variable>(operand)) ++uses[var->varId];
						}
					}
				}
			}

			for (size_t i = 1; i < calleeBlocks.size(); ++i)
			{
				auto& calleeBlock = calleeBlocks[i];
				auto nodeId = callerCFG.AddNode(calleeBlock->GetType(), true);

				blockMap.insert({ ILLabel(calleeBlock->GetId()), ILLabel(nodeId) });
			}

			for (size_t i = 1; i < calleeBlocks.size(); ++i)
			{
				auto& calleeBlock = calleeBlocks[i];
				auto mappedBlockId = blockMap[ILLabel(calleeBlock->GetId())].value;

				for (auto predId : calleeBlock->GetPredecessors())
				{
					auto predIdMapped = blockMap[ILLabel(predId)].value;
					callerCFG.Link(predIdMapped, mappedBlockId);
				}

				auto& callerBlock = callerCFG.GetNode(mappedBlockId);
				if (callerBlock->GetType() == ControlFlowType_Exit)
				{
					callerBlock->SetType(ControlFlowType_Unconditional);
					callerCFG.Link(mappedBlockId, exitNode->GetId());
					// do not eagerly insert jump instruction here, this can cause issues with remapping.
				}
			}
		}

		ILVarId FunctionInliner::InlineContext::RemapVarId(const ILVarId& varId)
		{
			auto* caller = this->caller->GetContext();
			auto* callee = this->callee->GetContext();
			auto& callerMetadata = caller->metadata;
			auto& calleeMetadata = callee->metadata;

			ILVarId newVarId;
			auto strippedVarId = varId.StripVersion();
			auto it = baseVarMap.find(strippedVarId);

			if (it != baseVarMap.end())
			{
				newVarId = it->second;
			}
			else
			{
				auto& var = calleeMetadata.GetVar(varId);
				auto& newVar = callerMetadata.CloneVar(varId, var);
				baseVarMap[strippedVarId] = newVar.id;
				newVarId = newVar.id;
			}

			newVarId = newVarId.WithVersion(varId.version());
			if (callerVersions.initialized)
			{
				auto& version = callerVersions.values[newVarId.StripVersion()];
				version = std::max(version, newVarId.version());
			}
			varIdMap[varId] = newVarId;
			return newVarId;
		}

		void FunctionInliner::InlineContext::CloneInstruction(Instruction& instr, BasicBlock* block, BasicBlock::instr_iterator insertTarget)
		{
			if (auto loadParam = dyn_cast<LoadParamInstr>(&instr))
			{
				auto* argument = callSite->GetArgument(loadParam->GetParamIdx());
				auto dst = loadParam->GetResult();
				if (auto* constant = dyn_cast<Constant>(argument))
				{
					auto newVarId = RemapVarId(dst);
					block->InsertInstrO<MoveInstr>(insertTarget, newVarId, constant->imm());
				}
				else
				{
					varIdMap[dst] = cast<Variable>(argument)->varId;
				}

				return;
			}
			else if (auto retInstr = dyn_cast<ReturnInstr>(&instr))
			{
				auto src = retInstr->GetReturnValue();
				
				if (auto var = dyn_cast<Variable>(src))
				{
					auto itt = varIdMap.find(var->varId);
					HXSL_ASSERT(itt != varIdMap.end(), "Variable has no mapping, this should never happen while inlining.");
					auto varId = itt->second;

					if (multiBlockMode && varId.StripVersion() == returnVarId.StripVersion())
					{
						returnVars.push_back(varId);
					}
					else
					{
						auto callSiteRetId = AddReturnVar();
						auto* previous = dyn_cast<ResultInstr>(instr.GetPrev());
						if (multiBlockMode && isa<ReturnInstr>(callSite->GetNext())
							&& previous && previous->GetResult() == var->varId
							&& !isa<LoadParamInstr>(previous) && !isa<PhiInstr>(previous)
							&& calleeUses.values.at(var->varId) == 1)
						{
							// A result used only by this return can be written directly to the return version.
							cast<ResultInstr>(&block->GetInstructions().back())->SetResult(callSiteRetId);
						}
						else
						{
							block->InsertInstrO<MoveInstr>(insertTarget, callSiteRetId, varId);
						}
					}
				}
				else if (auto constant = dyn_cast<Constant>(src))
				{
					block->InsertInstrO<MoveInstr>(insertTarget, AddReturnVar(), constant->imm());
				}
				else
				{
					HXSL_ASSERT(false, "Unhandled return value type in inliner.");
				}

				if (multiBlockMode)
				{
					block->AddInstrNO<JumpInstr>(OpCode_Jump, ILLabel(exitNode->GetId()));
				}

				return;
			}

			auto& callerCFG = caller->GetContext()->GetCFG();
			auto clonedInstr = instr.Clone(callerCFG.allocator);
			if (auto resInstr = dyn_cast<ResultInstr>(clonedInstr))
			{
				auto varId = resInstr->GetResult();
				ILVarId newVarId = RemapVarId(varId);
				resInstr->SetResult(newVarId);
			}
			if (auto* phi = dyn_cast<PhiInstr>(clonedInstr))
			{
				// A loop phi can read a value defined in a block we have yet to clone.
				clonedPhis.push_back(phi);
				block->InsertInstr(insertTarget, clonedInstr);
				return;
			}

			for (auto& op : clonedInstr->GetOperands())
			{
				if (auto var = dyn_cast<Variable>(op))
				{
					auto it = varIdMap.find(var->varId);
					HXSL_ASSERT(it != varIdMap.end(), "Variable has no mapping, this should never happen while inlining.");
					var->varId = it->second;
				}
				else if (auto label = dyn_cast<Label>(op))
				{
					auto it = blockMap.find(label->label);
					HXSL_ASSERT(it != blockMap.end(), "Block has no mapping, this should never happen while inlining.");
					label->label = it->second;
				}
				else
				{
					caller->GetContext()->GetMetadata().RemapTypeOperand(op);
				}
			}

			if (auto* call = dyn_cast<CallInstr>(clonedInstr))
			{
				auto* target = call->GetFunction();
				target->funcId = caller->GetContext()->GetMetadata().RegFunc(target->funcId->func);
				target->funcId->AddCallSite(call);
			}
			block->InsertInstr(insertTarget, clonedInstr);
		}

		void FunctionInliner::InlineAtSite(FunctionLayout* callerLayout, FunctionLayout* calleeLayout, CallInstr* site)
		{
			VariableCounts callerVersions;
			VariableCounts calleeUses;
			InlineAtSite(callerLayout, calleeLayout, site, callerVersions, calleeUses);
		}

		void FunctionInliner::InlineAtAllSites(FunctionLayout* caller, FunctionLayout* callee, const Span<CallInstr*>& sites, VariableCounts& callerVersions)
		{
			VariableCounts calleeUses;
			for (auto* site : sites) InlineAtSite(caller, callee, site, callerVersions, calleeUses);
		}

		void FunctionInliner::InlineAtSite(FunctionLayout* callerLayout, FunctionLayout* calleeLayout, CallInstr* site, VariableCounts& callerVersions, VariableCounts& calleeUses)
		{
			InlineContext ctx = { callerLayout, calleeLayout, site, callerVersions, calleeUses };

			auto* caller = callerLayout->GetContext();
			auto* callee = calleeLayout->GetContext();
			auto& callerCFG = caller->cfg;
			auto& calleeCFG = callee->cfg;
			auto& callerMetadata = caller->metadata;
			auto& calleeMetadata = callee->metadata;

			auto block = site->GetParent();
			auto insertTarget = BasicBlock::instr_iterator(site);

			ctx.returnVarId = site->GetResult();
			ctx.exitNode = block;
			bool domTreeAltered = false;
			auto& calleeBlocks = calleeCFG.GetNodes();

			ctx.blockMap.insert({ ILLabel(calleeBlocks[0]->GetId()), ILLabel(block->GetId()) });
			if (calleeBlocks.size() > 1) // split block.
			{
				if (!callerVersions.initialized)
				{
					callerVersions.initialized = true;
					auto& versions = callerVersions.values;
					for (const auto& callerBlock : callerCFG.GetNodes())
					{
						for (const auto& instr : *callerBlock)
						{
							auto result = dyn_cast<ResultInstr>(&instr);
							if (!result) continue;
							auto id = result->GetResult();
							auto& version = versions[id.StripVersion()];
							version = std::max(version, id.version());
						}
					}
				}
				auto newNodeId = callerCFG.SplitNode(block->GetId(), insertTarget);
				callerCFG.Unlink(block->GetId(), newNodeId);
				ctx.exitNode = callerCFG.GetNode(newNodeId).get();
				ctx.multiBlockMode = true;
				domTreeAltered = true;
			}

			ctx.PrepareBlockMapping();

			for (auto& calleeBlock : calleeBlocks)
			{
				auto targetBlockId = ctx.blockMap[ILLabel(calleeBlock->GetId())];
				auto targetBlock = callerCFG.GetNode(targetBlockId.value).get();
				auto targetPosition = ctx.multiBlockMode ? targetBlock->end() : insertTarget;
				for (auto& instr : *calleeBlock)
				{
					ctx.CloneInstruction(instr, targetBlock, targetPosition);
				}
			}
			for (auto* phi : ctx.clonedPhis)
			{
				for (auto* operand : phi->GetOperands())
				{
					auto* var = cast<Variable>(operand);
					auto it = ctx.varIdMap.find(var->varId);
					HXSL_ASSERT(it != ctx.varIdMap.end(), "Phi input has no mapping while inlining.");
					var->varId = it->second;
				}
				callerMetadata.AddPhiNode(phi);
			}
			if (ctx.multiBlockMode && ctx.returnVars.size() > 0)
			{
				auto exitNode = ctx.exitNode;
				auto& returnVars = ctx.returnVars;
				auto returnVarCount = returnVars.size();
				auto phi = cast<PhiInstr>(exitNode->ReplaceInstrO<PhiInstr>(site, site->GetResult(), returnVarCount));
				for (size_t i = 0; i < returnVarCount; ++i)
				{
					phi->GetOperands()[i] = exitNode->GetParent()->Alloc<Variable>(returnVars[i]);
				}
				caller->metadata.AddPhiNode(phi);
			}
			else
			{
				HXSL_ASSERT(ctx.returnVars.size() <= 1, "Single block merge has multiple return vars, this should never happen.");
				ctx.exitNode->RemoveInstr(site);
			}

			if (domTreeAltered)
			{
				callerCFG.RebuildDomTree();
			}
		}

		/// <summary>
		/// Configuration struct that defines cost heuristics for function inlining decisions. Each member represents a cost metric used to evaluate whether inlining a function is beneficial.
		/// Higher = more expensive, Lower = cheaper
		/// </summary>
		struct InlinerCostHeuristics
		{
			float BaseCost = -10;
			float InstrCostExpMul = 0.015f;
			float InstrCostMul = 25.0f;
			float ControlFlowCost = 10;
			float ReturnCost = -2;
			float LoadParamCost = -3;
			float MemoryOpCost = 1.0f;
			float ArithmeticOpCost = 0.1f;

			float ConstantCost = -2;
			float MaxInlineCost = 20;
			float MinInlineCost = -20;
		};

		float FunctionInliner::ComputeInlineCost(FunctionLayout* funcLayout)
		{
			auto* function = funcLayout->GetContext();
			auto& cfg = function->cfg;
			auto& metadata = function->metadata;

			InlinerCostHeuristics heuristics;

			float totalCost = heuristics.BaseCost;
			size_t instrCount = 0;
			for (auto& block : cfg.GetNodes())
			{
				instrCount += block->GetInstructions().size();

				if (block->NumPredecessors() > 1 || block->NumSuccessors() > 1)
				{
					totalCost += heuristics.ControlFlowCost;
				}
				for (auto& instr : *block)
				{
					if (isa<ReturnInstr>(&instr))
					{
						totalCost += heuristics.ReturnCost;
					}
					else if (isa<LoadParamInstr>(&instr))
					{
						totalCost += heuristics.LoadParamCost;
					}
					else if (isa<LoadInstr>(&instr) || isa<StoreInstr>(&instr) || isa<StackAllocInstr>(&instr))
					{
						totalCost += heuristics.MemoryOpCost;
					}
					else if (isa<BinaryInstr>(&instr) || isa<UnaryInstr>(&instr))
					{
						totalCost += heuristics.ArithmeticOpCost;
					}
					for (auto& op : instr.GetOperands())
					{
						if (auto constant = dyn_cast<Constant>(op))
						{
							totalCost += heuristics.ConstantCost;
						}
					}
				}
			}

			totalCost += (1 - std::exp(-static_cast<float>(instrCount) * heuristics.InstrCostExpMul)) * heuristics.InstrCostMul;
			totalCost = std::clamp(totalCost, heuristics.MinInlineCost, heuristics.MaxInlineCost);
			return totalCost;
		}


		dense_set<FunctionLayout*> FunctionInliner::Inline(const Span<FunctionLayout*> functions)
		{
			FuncCallGraph callGraph = FuncCallGraph();

			for (auto& functionLayout : functions)
			{
				auto function = functionLayout->GetContext();
				if (function->empty()) continue;
				auto* node = callGraph.AddFunction(functionLayout);
				node->SetInlineCost(ComputeInlineCost(functionLayout));
			}

			for (auto& functionLayout : functions)
			{
				auto function = functionLayout->GetContext();
				if (function->empty()) continue;
				auto& metadata = function->metadata;
				for (auto& call : metadata.functions)
				{
					callGraph.AddCall(functionLayout, call->func);
				}
			}

			callGraph.UpdateSCCs();

			auto& nodes = callGraph.GetNodes();
			auto& sccs = callGraph.GetSCCs();

			DAGGraph<size_t> sccGraph = DAGGraph<size_t>();
			for (size_t scc = 0; scc < sccs.size(); ++scc)
			{
				sccGraph.AddNode(scc);
			}

			for (size_t u = 0; u < nodes.size(); ++u)
			{
				auto& node = nodes[u];
				size_t su = node->GetSCCIndex();
				for (size_t v : nodes[u]->GetDependencies())
				{
					size_t sv = nodes[v]->GetSCCIndex();
					if (su != sv)
					{
						sccGraph.AddEdge(su, sv);
					}
				}
			}

			std::vector<size_t> sccOrder = sccGraph.TopologicalSort(true); // true == bottom-up order

			bool inlineExtern = options.Get<InlinerInlineExtern>();
			dense_set<FunctionLayout*> dirtyFunctions;
			static constexpr float MaxCost = 2.0f;
			for (auto callerScc : sccOrder)
			{
				for (size_t callerNode : sccs[callerScc])
				{
					auto* callerLayout = nodes[callerNode]->GetFunction();
					auto* caller = callerLayout->GetContext();
					auto& metadata = caller->metadata;
					if (caller->empty() || (caller->IsExtern() && !inlineExtern)) continue;

					auto calls = metadata.functions;
					VariableCounts callerVersions;
					for (auto* call : calls)
					{
						if (!call->HasCallSites()) continue;
						auto* calleeLayout = call->func;
						size_t calleeNode = callGraph.GetIndex(calleeLayout);
						size_t calleeScc = nodes[calleeNode]->GetSCCIndex();

						if (callerScc == calleeScc || (calleeLayout->IsExtern() && !inlineExtern))
						{
							continue;
						}

						auto* callee = calleeLayout->GetContext();
						float inlineCost = callGraph.GetNode(calleeLayout)->GetInlineCost();
						if (inlineCost > MaxCost)
						{
							continue;
						}

						auto& callSites = call->GetCallSites();
						std::vector<CallInstr*> sites(callSites.begin(), callSites.end());
						call->ClearCallSites();
						InlineAtAllSites(callerLayout, calleeLayout, sites, callerVersions);
						if (!call->HasCallSites())
						{
							metadata.RemoveFunc(call);
						}

#if HXSL_DEBUG
						ScopedCompilerOutput::Trace() << "Inliner:" << std::endl;
						caller->cfg.Print();
#endif
						dirtyFunctions.insert(callerLayout);
					}
				}
			}

			return dirtyFunctions;
		}
	}
}
