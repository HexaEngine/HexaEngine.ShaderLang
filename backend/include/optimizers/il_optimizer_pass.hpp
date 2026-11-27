#ifndef IL_OPTIMIZER_PASS_HPP
#define IL_OPTIMIZER_PASS_HPP

#include "pch/il.hpp"

namespace HXSL
{
	namespace Backend
	{
		enum OptimizerPassResult
		{
			OptimizerPassResult_None,
			OptimizerPassResult_Changed,
			OptimizerPassResult_Rerun,
		};

		enum class PassFlags : uint8_t
		{
			None = 0,
			Changed = 1 << 0,
			PrunedBranch = 1 << 1,
		};

		DEFINE_FLAGS_OPERATORS(PassFlags, uint8_t)

		class ILOptimizerPass : protected ILMutatorBase
		{
			PassFlags flags = PassFlags::None;
		protected:
			ILContext* context;

			DEFINE_FLAGS_MEMBERS(PassFlags, Flags, flags)

			void RemoveUnreachableBlocks();
			void FinishBranchPruning();
			void DiscardInstr(Instruction& instr) override
			{
				ILMutatorBase::DiscardInstr(instr);
				MarkChanged();
			}

			void ClearState() noexcept { SetFlagsFlags(PassFlags::None); }
			void MarkChanged() noexcept { SetFlagsFlag(PassFlags::Changed, true); }
			bool HasChanged() const noexcept { return HasFlagsFlag(PassFlags::Changed); }
			void MarkBranchPruned() noexcept { SetFlagsFlag(PassFlags::PrunedBranch, true); }
			bool HasPrunedBranch() const noexcept { return HasFlagsFlag(PassFlags::PrunedBranch); }

		public:
			ILOptimizerPass(ILContext* context) : ILMutatorBase(context->GetMetadata()), context(context) {}
			virtual std::string GetName() = 0;
			virtual OptimizerPassResult Run() = 0;
			virtual ~ILOptimizerPass() = default;
		};
	}
}

#endif
