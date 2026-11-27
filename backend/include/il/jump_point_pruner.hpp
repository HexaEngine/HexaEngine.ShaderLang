#ifndef JUMP_POINT_PRUNER_HPP
#define JUMP_POINT_PRUNER_HPP

#include "il_container.hpp"
#include "jump_table.hpp"

namespace HXSL
{
	namespace Backend
	{
		class JumpPointPruner
		{
		public:
			static void Prune(ILContainer& instructions, JumpTable& jumpTable);
		};
	}
}

#endif
