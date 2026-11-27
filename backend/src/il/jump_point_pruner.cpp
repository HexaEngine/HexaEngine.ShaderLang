#include "il/jump_point_pruner.hpp"

namespace HXSL
{
	namespace Backend
	{
		void JumpPointPruner::Prune(ILContainer& instructions, JumpTable& jumpTable)
		{
			// Only branches in the final instruction order need jump table entries.
			JumpTable referencedTargets;
			std::vector<ILLabel> remappedLabels(jumpTable.locations.size(), INVALID_JUMP_LOCATION);
			for (auto& instruction : instructions)
			{
				if (auto* jump = dyn_cast<JumpInstr>(&instruction))
				{
					auto& label = jump->GetLabel()->label;
					auto& remapped = remappedLabels[label.value];
					if (remapped == INVALID_JUMP_LOCATION)
					{
						remapped = referencedTargets.Allocate(jumpTable.GetLocation(label));
					}
					label = remapped;
				}
			}
			jumpTable.locations.swap(referencedTargets.locations);
		}
	}
}
