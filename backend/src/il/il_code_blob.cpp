#include "il/il_code_blob.hpp"
#include "il/rpo_merger.hpp"
#include "il/jump_point_pruner.hpp"
#include "il/il_encoding.hpp"

namespace HXSL
{
	namespace Backend
	{
		template<typename T>
		using CoTask = TrampolineTask<T>;

		void ILCodeBlob::FromContext(ILContext* context)
		{
			auto& cfg = context->GetCFG();
			auto& ctxMetadata = context->GetMetadata();
			RPOMerger rpoMerger = RPOMerger(cfg);
			jumpTable.Resize(cfg.size());
			rpoMerger.Merge(allocator, ctxMetadata, metadata, instructions, jumpTable);

			JumpPointPruner::Prune(instructions, jumpTable);
		}

		void ILCodeBlob::Print(std::ostream& output) const
		{
			output << "{" << std::endl;
			for (auto& instr : instructions)
			{
				size_t offset = 0;
				while (true)
				{
					auto it = std::find(jumpTable.locations.begin() + offset, jumpTable.locations.end(), &instr);
					if (it == jumpTable.locations.end())
					{
						break;
					}
					auto index = std::distance(jumpTable.locations.begin(), it);
					output << "loc_" << index << ":" << std::endl;
					offset = index + 1;
				}
				output << "    " << ToString(instr, metadata) << std::endl;
			}
			output << "}" << std::endl;
		}

		void ILCodeBlob::Write(Stream* stream, ModuleWriterContext& context)
		{
			metadata.Write(stream, context);
			stream->WriteLEB128(static_cast<uint32_t>(instructions.size()));

			ILWriterOptions options = { false, metadata };
			ILWriter writer(stream, options);
			dense_map<const Instruction*, uint32_t> instrMap;
			uint32_t instrIndex = 0;
			for (auto& instr : instructions)
			{
				instrMap[&instr] = instrIndex++;
				writer.Write(instr);
			}

			auto& labels = jumpTable.locations;
			stream->WriteLEB128(static_cast<uint32_t>(labels.size()));
			for (auto& label : labels)
			{
				uint32_t locIndex = instrMap[label];
				stream->WriteLEB128(locIndex);
			}
		}

		CoTask<void> ILCodeBlob::Read(Stream* stream, ModuleReader& context)
		{
			co_await metadata.Read(stream, context);
			auto instrCount = stream->ReadLEB128<uint32_t>();

			ILReaderOptions options = { allocator, metadata, false };
			ILReader reader(stream, options);

			std::vector<Instruction*> instructionsArray;
			for (uint32_t i = 0; i < instrCount; ++i)
			{
				auto instr = reader.Read();
				instructions.append_move(instr);
				instructionsArray.push_back(instr);
			}

			auto labelCount = stream->ReadLEB128<uint32_t>();
			jumpTable.Resize(labelCount);
			for (uint32_t i = 0; i < labelCount; ++i)
			{
				auto locIndex = stream->ReadLEB128<uint32_t>();
				jumpTable.locations[i] = instructionsArray[static_cast<size_t>(locIndex)];
			}
		}
	}
}