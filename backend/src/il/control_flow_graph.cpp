#include "logging/compiler_output.hpp"
#include "il/control_flow_graph.hpp"
#include "il/lt_dominator_tree.hpp"
#include "il/il_context.hpp"

#include "pch/std.hpp"

namespace HXSL
{
	namespace Backend
	{
		ControlFlowGraph::ControlFlowGraph(ILContext* context) : context(context), allocator(context->allocator), metadata(context->GetMetadata()) {}

		void ControlFlowGraph::Build(ILContainer& container, JumpTable& jumpTable)
		{
			nodes.clear();

			std::unordered_map<Instruction*, size_t> instrToNode;
			std::unordered_set<Instruction*> blockStarts;

			for (auto& loc : jumpTable.locations)
			{
				blockStarts.insert(loc);
			}

			size_t currentIdx = AddNode(ControlFlowType_Normal);

			while (auto instr = container.pop_front_move())
			{
				if (blockStarts.contains(instr))
				{
					currentIdx = AddNode(ControlFlowType_Normal);
				}

				auto next = instr->GetNext();
				auto& node = *GetNode(currentIdx);
				node.AddInstr(instr);
				instrToNode.insert({ instr, currentIdx });

				switch (instr->GetOpCode())
				{
				case OpCode_Jump:
				{
					node.type = ControlFlowType_Unconditional;
					currentIdx = AddNode(ControlFlowType_Normal);
				}
				break;
				case OpCode_JumpZero:
				case OpCode_JumpNotZero:
				{
					node.type = ControlFlowType_Conditional;
					currentIdx = AddNode(ControlFlowType_Normal);
				}
				break;
				case OpCode_Return:
				case OpCode_Discard:
					node.type = ControlFlowType_Exit;
					if (next)
					{
						currentIdx = AddNode(ControlFlowType_Normal);
					}
					break;
				}
			}

			for (auto& pnode : nodes)
			{
				auto& node = *pnode;
				if (node.instructions.empty())
					continue;

				auto& lastInstr = node.instructions.back();
				Instruction* term = &lastInstr;

				switch (lastInstr.GetOpCode())
				{
				case OpCode_Jump:
				{
					auto& jump = *cast<JumpInstr>(&lastInstr);
					auto label = jump.GetLabel();
					auto target = jumpTable.GetLocation(label->label);
					auto targetNode = instrToNode[target];
					label->label = ILLabel(targetNode);
					Link(node.id, instrToNode[target]);
					break;
				}
				case OpCode_JumpZero:
				case OpCode_JumpNotZero:
				{
					auto& jump = *cast<JumpInstr>(&lastInstr);
					auto label = jump.GetLabel();
					auto target = jumpTable.GetLocation(label->label);
					auto targetNode = instrToNode[target];
					label->label = ILLabel(targetNode);
					Link(node.id, targetNode);
					if (targetNode != node.id + 1)
					{
						Link(node.id, node.id + 1);
					}
					break;
				}
				default:
				{
					Link(node.id, node.id + 1);
					if (term->GetNext())
					{
						Link(node.id, instrToNode[term->GetNext()]);
					}
					break;
				}
				}
			}

			RebuildDomTree();
		}

		void ControlFlowGraph::RebuildDomTree()
		{
			LTDominatorTree tree = LTDominatorTree(*this);
			idom = tree.Compute(0);
			const size_t n = nodes.size();

			domTreeChildren.clear();
			domTreeChildren.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				if (idom[i] != i && idom[i] != static_cast<size_t>(-1))
				{
					domTreeChildren[idom[i]].push_back(i);
				}
			}

			domFront = tree.ComputeDominanceFrontiers(idom, domTreeChildren);

			domIn.resize(n);
			domOut.resize(n);
			size_t time = 0;
			std::stack<std::pair<size_t, bool>> walkStack;
			walkStack.push({ 0, false });
			while (!walkStack.empty())
			{
				auto [v, visited] = walkStack.top();
				walkStack.pop();
				if (visited)
				{
					domOut[v] = time++;
				} 
				else
				{
					domIn[v] = time++;
					walkStack.push({ v, true });
					for (auto child : domTreeChildren[v])
					{
						walkStack.push({ child, false });
					}
				}
			}
		}

		void ControlFlowGraph::UpdatePhiInputs(size_t removedPred, size_t targetBlock)
		{
			auto& block = *nodes[targetBlock];

			const auto slot = block.GetPredecessorIndex(removedPred);
			if (slot == static_cast<size_t>(-1)) return;

			for (auto it = block.begin(); it != block.end();)
			{
				auto* phi = dyn_cast<PhiInstr>(&*it++);
				if (!phi) break;

				auto& inputs = phi->GetOperands();
				if (inputs.size() == 2)
				{
					std::erase(metadata.phiNodes, phi);
					block.ReplaceInstrO<MoveInstr>(phi, phi->GetResult(), inputs[1 - slot]);
				}
				else if (inputs.size() > 2)
				{
					std::move(inputs.begin() + slot + 1, inputs.end(), inputs.begin() + slot);
					inputs.resize(inputs.size() - 1);
				}
			}
		}

		void ControlFlowGraph::Unlink(size_t from, size_t to)
		{
			UpdatePhiInputs(from, to);
			nodes[from]->RemoveSuccessor(to);
			nodes[to]->RemovePredecessor(from);
		}

		void ControlFlowGraph::RemoveNode(size_t index)
		{
			auto& node = *nodes[index];
			for (auto& pred : node.predecessors)
			{
				nodes[pred]->RemoveSuccessor(index);
			}
			for (auto& succs : node.successors)
			{
				UpdatePhiInputs(index, succs);
				nodes[succs]->RemovePredecessor(index);
			}

			auto last = nodes.size() - 1;
			if (last == index)
			{
				nodes.pop_back();
				return;
			}

			std::swap(nodes[index], nodes[last]);

			auto& swapped = *nodes[index];
			swapped.id = index;

			for (auto pred : swapped.predecessors)
			{
				auto& predecessor = *nodes[pred == last ? index : pred];
				for (auto& s : predecessor.successors)
				{
					if (s == last)
					{
						s = index;
						for (auto& instr : predecessor.instructions)
						{
							if (auto jump = dyn_cast<JumpInstr>(&instr))
							{
								auto label = jump->GetLabel();
								if (label->label.value == last)
								{
									label->label = ILLabel(index);
								}
							}
						}
					}
				}
			}

			for (auto succs : swapped.successors)
			{
				for (auto& p : nodes[succs == last ? index : succs]->predecessors)
				{
					if (p == last) p = index;
				}
			}

			nodes.pop_back();
		}

		void ControlFlowGraph::MergeNodes(size_t from, size_t to)
		{
			auto& src = nodes[from];
			auto& dst = nodes[to];

			for (auto& pred : src->predecessors)
			{
				nodes[pred]->RemoveSuccessor(from);
				Link(pred, to);
			}
			src->predecessors.clear();

			for (auto& succs : src->successors)
			{
				nodes[succs]->RemovePredecessor(from);
				Link(to, succs);
			}
			src->successors.clear();

			for (auto& instr : src->instructions)
			{
				instr.SetParent(dst.get());
			}

			dst->instructions.prepend_move(src->instructions);

			RemoveNode(from);
		}

		size_t ControlFlowGraph::SplitNode(size_t nodeAId, BasicBlock::instr_iterator at)
		{
			auto nodeA = nodes[nodeAId].get();
			auto nodeBId = AddNode(nodeA->GetType());
			auto nodeB = nodes[nodeBId].get();

			nodeA->instructions.split_before_prepend(&*at, nodeB->instructions);

			for (auto& instr : nodeB->instructions)
			{
				instr.SetParent(nodeB);
			}

			for (auto& succ : nodeA->GetSuccessors())
			{
				nodeB->AddSuccessor(succ);
				nodes[succ]->ReplacePredecessor(nodeAId, nodeBId);
			}

			nodeA->successors.clear();
			nodeA->SetType(ControlFlowType_Normal); // override the type before calling Link or else it might get rejected if type was exit.
			Link(nodeAId, nodeBId);

			return nodeBId;
		}

		void ControlFlowGraph::Print() const
		{
			auto fn = context->GetFunction();
			ScopedCompilerOutput::Trace() << fn->ToString() << "\n";

			for (const auto& node : nodes)
			{
				ScopedCompilerOutput::Trace() << "Node " << node->id << " [" << ToString(node->type) << "]\n";

				ScopedCompilerOutput::Trace() << "  Instructions:\n";
				for (const auto& instr : node->instructions)
				{
					ScopedCompilerOutput::Trace() << "    " << ToString(instr, metadata) << "\n";
				}

				ScopedCompilerOutput::Trace() << "  Predecessors: ";
				for (size_t pred : node->predecessors)
				{
					ScopedCompilerOutput::Trace() << pred << " ";
				}
				ScopedCompilerOutput::Trace() << "\n";

				ScopedCompilerOutput::Trace() << "  Successors: ";
				for (size_t succ : node->successors)
				{
					ScopedCompilerOutput::Trace() << succ << " ";
				}
				ScopedCompilerOutput::Trace() << "\n";
			}
		}
	}
}