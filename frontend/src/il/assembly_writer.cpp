#include "assembly_writer.hpp"
#include <core/module_writer.hpp>

namespace HXSL
{
	using AssemblyHeader = AssemblyFormat::AssemblyHeader;
	using RecordId = Backend::RecordId;
	using ModuleWriter = Backend::ModuleWriter;

	void AssemblyWriter::Write(Assembly* assembly)
	{
		auto langId = assembly->GetLanguageIdentifier();
		auto arch = assembly->GetArchitecture();
		auto* entryPoint = assembly->GetEntryPoint();
		AssemblyHeader header = { langId, arch, {} };
		auto headerPosition = stream->Position();
		header.Write(stream.Get());

		auto references = assembly->GetReferencedAssemblies();
		stream->WriteLEB128(static_cast<uint32_t>(references.size()));
		for (auto& ref : references)
		{
			stream->WriteString(ref.name);
		}

		auto module = assembly->GetModule();
		ModuleWriter writer = { stream };
		writer.Write(module);

		if (entryPoint)
		{
			header.entryPoint = writer.GetRecordId(entryPoint);
			auto end = stream->Position();
			stream->Position(headerPosition);
			header.Write(stream.Get());
			stream->Position(end);
		}
	}
}
