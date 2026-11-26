#ifndef ALGEBRAIC_SIMPLIFIER_HPP
#define ALGEBRAIC_SIMPLIFIER_HPP

#include "il_optimizer_pass.hpp"

namespace HXSL
{
	namespace Backend
	{
	class AlgebraicSimplifier : public ILOptimizerPass, CFGVisitor<EmptyCFGContext>
	{
		bool prunedBranch = false;
		void RemoveUnreachableBlocks();
		void Visit(size_t index, BasicBlock& node, EmptyCFGContext& context) override;

	public:
		AlgebraicSimplifier(ILContext* context) : ILOptimizerPass(context), CFGVisitor(context->GetCFG())
		{
		}

		std::string GetName() override { return "AlgebraicSimplifier"; }

		OptimizerPassResult Run() override;
	};
	}
}

#endif