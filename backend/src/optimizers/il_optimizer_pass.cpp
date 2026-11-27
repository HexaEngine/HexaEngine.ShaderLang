#include "optimizers/il_optimizer_pass.hpp"

namespace HXSL::Backend
{
	void ILOptimizerPass::FinishBranchPruning()
	{
		if (!HasPrunedBranch()) return;

		RemoveUnreachableBlocks();
		context->GetCFG().RebuildDomTree();
		SetFlagsFlag(PassFlags::PrunedBranch, false);
	}

	void ILOptimizerPass::RemoveUnreachableBlocks()
	{
		auto& cfg = context->GetCFG();
		if (cfg.empty()) return;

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
					metadata.RemovePhiNode(phi);
				}
				if (auto* call = dyn_cast<CallInstr>(&instr))
				{
					call->GetFunction()->funcId->RemoveCallSite(call);
				}
			}
			cfg.RemoveNode(id);
		}
	}
}
