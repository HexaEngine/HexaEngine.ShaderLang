#include "ssa/ssa_reducer.hpp"

namespace HXSL
{
	namespace Backend
	{
		void SSAReducer::TryClearVersion(ILVarId& op)
		{
			auto it = phiMap.find(op);
			if (it != phiMap.end())
			{
				op = it->second;
			}
		}

		void SSAReducer::TryClearVersion(Operand* op)
		{
			auto var = dyn_cast<Variable>(op);
			if (!var) return;
			TryClearVersion(var->varId);
		}

		void SSAReducer::Visit(size_t index, BasicBlock& node, EmptyCFGContext& context)
		{
			lastUseIndex.clear();

			for (auto& instr : node)
			{
				if (isa<PhiInstr>(&instr))
				{
					DiscardInstr(instr);
					continue;
				}

				for (auto& op : instr.GetOperands())
				{
					TryClearVersion(op);
				}

				if (auto res = dyn_cast<ResultInstr>(&instr))
				{
					TryClearVersion(res->GetResult());
				}

				Prepare(instr);
			}

			for (auto& p : seenVars)
			{
				ILVarId varId = p;
				if (!IsTempVar(varId)) continue;

				auto type = metadata.GetTempVar(varId).typeId;
				MarkAsFree(type, varId);
			}

			for (auto& instr : node)
			{
				RemapOperandsAndResult(instr);
			}

			DiscardMarkedInstructs(node);
		}

		static bool IsSourceVariablePhi(const PhiInstr& phi)
		{
			auto result = phi.GetResult();
			if (result.temp()) return false;

			auto source = result.StripVersion();
			for (auto input : phi.GetOperands())
			{
				auto var = dyn_cast<Variable>(input);
				if (!var || var->varId.StripVersion() != source) return false;
			}

			return true;
		}

		void SSAReducer::Reduce()
		{
			if (metadata.GetPhiNodes().empty())
			{
				Traverse();
				return;
			}

			// Keep the existing mappings for sources that also participate in a mixed phi.
			std::vector<bool> mixedSources(metadata.variables.size());
			for (auto phi : metadata.GetPhiNodes())
			{
				if (IsSourceVariablePhi(*phi)) continue;

				auto result = phi->GetResult();
				if (!result.temp()) mixedSources[result.id()] = true;
				for (auto input : phi->GetOperands())
				{
					auto var = dyn_cast<Variable>(input);
					if (var && !var->varId.temp()) mixedSources[var->varId.id()] = true;
				}
			}

			for (auto phi : metadata.GetPhiNodes())
			{
				auto result = phi->GetResult();
				if (result.temp())
				{
					phiTemps.insert(result.StripVersion());
				}
				else if (IsSourceVariablePhi(*phi) && !mixedSources[result.id()])
				{
					result = result.StripVersion();
					phiMap.insert({ phi->GetResult(), result });
				}

				for (auto& p : phi->GetOperands())
				{
					phiMap.insert({ cast<Variable>(p)->varId, result });
				}
			}

			Traverse();
		}
	}
}