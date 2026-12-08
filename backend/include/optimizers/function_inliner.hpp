#ifndef FUNCTION_INLINER_HPP
#define FUNCTION_INLINER_HPP

#include "common.hpp"

namespace HXSL
{
	namespace Backend
	{
		class FunctionInliner
		{
			const OptionCollection& options;
			struct VariableCounts
			{
				dense_map<ILVarId, uint32_t> values;
				bool initialized = false;
			};

			struct InlineContext
			{
				FunctionLayout* caller;
				FunctionLayout* callee;
				CallInstr* callSite;

				dense_map<ILVarId, ILVarId> varIdMap;
				dense_map<ILVarId, ILVarId> baseVarMap;
				dense_map<ILLabel, ILLabel> blockMap;
				std::vector<PhiInstr*> clonedPhis;
				ILVarId returnVarId;
				std::vector<ILVarId> returnVars;
				VariableCounts& callerVersions;
				VariableCounts& calleeUses;
				BasicBlock* exitNode;
				bool multiBlockMode;

				InlineContext(FunctionLayout* caller, FunctionLayout* callee, CallInstr* callSite, VariableCounts& callerVersions, VariableCounts& calleeUses)
					: caller(caller), callee(callee), callSite(callSite), returnVarId(callSite->GetResult()),
					callerVersions(callerVersions), calleeUses(calleeUses), exitNode(nullptr), multiBlockMode(false)
				{
				}

				void PrepareBlockMapping();

				ILVarId RemapVarId(const ILVarId& varId);

				void CloneInstruction(Instruction& instr, BasicBlock* block, BasicBlock::instr_iterator target);

				ILVarId AddReturnVar()
				{
					auto callSiteRetId = returnVarId;
					if (multiBlockMode)
					{
						auto& version = callerVersions.values[returnVarId.StripVersion()];
						callSiteRetId = returnVarId.WithVersion(++version);
					}
					returnVars.push_back(callSiteRetId);
					return callSiteRetId;
				}
			};

			float ComputeInlineCost(FunctionLayout* funcLayout);
			void InlineAtSite(FunctionLayout* caller, FunctionLayout* callee, CallInstr* site, VariableCounts& callerVersions, VariableCounts& calleeUses);
			void InlineAtAllSites(FunctionLayout* caller, FunctionLayout* callee, const Span<CallInstr*>& sites, VariableCounts& callerVersions);

		public:
			FunctionInliner(const OptionCollection& options) : options(options)
			{
			}

			void InlineAtSite(FunctionLayout* caller, FunctionLayout* callee, CallInstr* site);
			void InlineAtAllSites(FunctionLayout* caller, FunctionLayout* callee, const Span<CallInstr*>& sites)
			{
				VariableCounts callerVersions;
				InlineAtAllSites(caller, callee, sites, callerVersions);
			}

			dense_set<FunctionLayout*> Inline(const Span<FunctionLayout*> functions);
		};
	}
}

#endif
