#include "module_builder.hpp"
#include "il/il_context.hpp"
#include "il_builder.hpp"

namespace HXSL
{
	using namespace Backend;

	std::unique_ptr<Module> ModuleBuilder::Convert(CompilationUnit* compilation)
	{
		module = std::make_unique<Module>();
		for (auto& ns : compilation->GetNamespaces())
		{
			module->AddNamespace(ConvertNamespace(ns));
		}

		module->SetAllFunctions(module->GetAllocator().CopySpan(functions));

		return std::move(module);
	}

	Backend::PointerLayout* ModuleBuilder::MakePointerType(Backend::TypeLayout* elementType)
	{
		auto it = pointerMap.find(elementType);
		if (it != pointerMap.end())
		{
			return it->second;
		}

		std::string name = elementType->GetName().str() + "*";
		PointerLayoutBuilder builder = PointerLayoutBuilder(*module);
		builder
			.Name(name)
			.Access(AccessModifier_Public)
			.ElementType(elementType);

		auto res = builder.Build();
		pointerMap.insert({ elementType, res });
		return res;
	}

	Backend::PointerLayout* ModuleBuilder::MakePointerType(SymbolDef* elementType)
	{
		return MakePointerType(ConvertType(elementType));
	}

	TypeLayout* ModuleBuilder::ConvertType(SymbolDef* type)
	{
		auto it = map.find(type);
		if (it != map.end())
		{
			return cast<TypeLayout>(it->second);
		}

		if (auto enm = dyn_cast<Enum>(type))
		{
			return ConvertEnum(enm);
		}

		if (auto prim = dyn_cast<Primitive>(type))
		{
			return ConvertPrimitive(prim);
		}

		if (auto strct = dyn_cast<Struct>(type))
		{
			return ConvertStruct(strct);
		}

		if (auto clss = dyn_cast<Class>(type))
		{
			return ConvertClass(clss);
		}

		HXSL_ASSERT(false, "Unhandled SymbolDef type, this should never happen.");
		return nullptr;
	}

	PrimitiveLayout* ModuleBuilder::ConvertPrimitive(Primitive* prim)
	{
		auto it = map.find(prim);
		if (it != map.end())
		{
			return cast<PrimitiveLayout>(it->second);
		}

		PrimitiveLayoutBuilder builder = PrimitiveLayoutBuilder(*module);
		builder
			.Name(prim->GetName())
			.Access(AccessModifier_Public)
			.Kind(prim->GetKind())
			.Class(prim->GetClass())
			.Rows(prim->GetRows())
			.Columns(prim->GetColumns());
		auto res = builder.Build();
		map.insert({ prim, res });
		return res;
	}

	FieldLayout* ModuleBuilder::ConvertField(Field* field)
	{
		auto it = map.find(field);
		if (it != map.end())
		{
			return cast<FieldLayout>(it->second);
		}

		FieldLayoutBuilder builder = FieldLayoutBuilder(*module);
		builder
			.Name(field->GetName())
			.Semantic(field->GetSemantic())
			.Access(field->GetAccessModifiers())
			.InterpolationModifier(field->GetInterpolationModifiers())
			.StorageClass(field->GetStorageClass())
			.Type(ConvertType(field->GetSymbolRef()->GetDeclaration()));

		auto res = builder.Build();
		map.insert({ field, res });
		return res;
	}

	ParameterLayout* ModuleBuilder::ConvertParameter(Parameter* param)
	{
		auto it = map.find(param);
		if (it != map.end())
		{
			return cast<ParameterLayout>(it->second);
		}

		ParameterLayoutBuilder builder = ParameterLayoutBuilder(*module);
		builder
			.Name(param->GetName())
			.Semantic(param->GetSemantic())
			.InterpolationModifier(param->GetInterpolationModifiers())
			.StorageClass(StorageClass_None)
			.ParameterFlags(param->GetParameterFlags())
			.Type(ConvertType(param->GetDeclaredType()));

		auto res = builder.Build();
		map.insert({ param, res });
		return res;
	}

	void ModuleBuilder::ConvertFunction(FunctionOverload* func, FunctionLayoutBuilder& builder)
	{
		builder
			.Name(func->GetName())
			.Access(func->GetAccessModifiers())
			.StorageClass(StorageClass_None)
			.FunctionFlags(func->GetFunctionFlags())
			.ReturnType(ConvertType(func->GetReturnType()));

		for (auto& param : func->GetParameters())
		{
			builder.AddParameter(ConvertParameter(param));
		}

		functions.push_back(builder.Peek());

		ILContext* context = module->GetAllocator().Alloc<ILContext>(module.get(), builder.Peek());

		auto& allocator = context->GetAllocator();

		ILContainer container = { allocator };
		JumpTable jumpTable = {};

		ILMetadataBuilder metaBuilder = ILMetadataBuilder(*this, context->GetMetadata());
		ILBuilder ilBuilder = ILBuilder(*this, context, metaBuilder, container, jumpTable);
		ilBuilder.Build(func);
		jumpTable.Prepare(container.empty() ? nullptr : &container.front());
		ilBuilder.Print();

		auto& cfg = context->GetCFG();
		cfg.Build(container, jumpTable);
		cfg.Print();

		builder.Context(context);
	}

	Backend::FunctionLayout* ModuleBuilder::ConvertFunction(FunctionOverload* func)
	{
		auto it = map.find(func);
		if (it != map.end())
		{
			return cast<FunctionLayout>(it->second);
		}

		if (func->IsExtern())
		{
			for (auto& externModule : externModules)
			{
				auto it = externModule->reverseMap.find(func);
				if (it != externModule->reverseMap.end())
				{
					auto f = cast<FunctionLayout>(it->second);
					RehydrateFunction(f);
					map.insert({ func, f });

					return f;
				}
			}
		}

		if (auto op = dyn_cast<OperatorOverload>(func)) return ConvertOperator(op);

		FunctionLayoutBuilder builder = FunctionLayoutBuilder(*module);
		map.insert({ func, builder.Peek() });
		ConvertFunction(func, builder);
		return builder.Build();
	}

	void ModuleBuilder::RehydrateFunction(Backend::FunctionLayout* func)
	{
		if (func->GetContext()) return;
		func->SetFlags(LayoutFlags::Extern);

		auto funcModule = func->GetModule();
		functions.push_back(func);

		auto blob = func->GetCodeBlob();
		ILContext* context = funcModule->GetAllocator().Alloc<ILContext>(module.get(), func, *blob);
		func->SetContext(context);

		auto& metadata = context->GetMetadata();
		for (auto& funcCall : metadata.functions)
		{
			RehydrateFunction(funcCall->func);
		}
	}

	Backend::OperatorLayout* ModuleBuilder::ConvertOperator(OperatorOverload* op)
	{
		auto it = map.find(op);
		if (it != map.end())
		{
			return cast<OperatorLayout>(it->second);
		}

		OperatorLayoutBuilder builder = OperatorLayoutBuilder(*module);
		map.insert({ op, builder.Peek() });
		ConvertFunction(op, builder);
		builder
			.Operator(op->GetOperator())
			.OperatorFlags(op->GetOperatorFlags());
		return builder.Build();
	}

	Backend::ConstructorLayout* ModuleBuilder::ConvertConstructor(ConstructorOverload* ctor)
	{
		auto it = map.find(ctor);
		if (it != map.end())
		{
			return cast<ConstructorLayout>(it->second);
		}

		ConstructorLayoutBuilder builder = ConstructorLayoutBuilder(*module);
		map.insert({ ctor, builder.Peek() });
		ConvertFunction(ctor, builder);
		return builder.Build();
	}

	StructLayout* ModuleBuilder::ConvertStruct(Struct* strct)
	{
		auto it = map.find(strct);
		if (it != map.end())
		{
			return cast<StructLayout>(it->second);
		}

		StructLayoutBuilder builder = StructLayoutBuilder(*module);
		map.insert({ strct, builder.Peek() });
		ConvertType(strct, builder);
		builder
			.StructFlags(StructLayoutFlags_None);
		auto res = builder.Build();
		return res;
	}

	Backend::StructLayout* ModuleBuilder::ConvertClass(Class* clss)
	{
		auto it = map.find(clss);
		if (it != map.end())
		{
			return cast<StructLayout>(it->second);
		}

		StructLayoutBuilder builder = StructLayoutBuilder(*module);
		map.insert({ clss, builder.Peek() });
		ConvertType(clss, builder);
		builder
			.StructFlags(StructLayoutFlags_Class);
		auto res = builder.Build();
		return res;
	}

	Backend::EnumLayout* ModuleBuilder::ConvertEnum(Enum* enm)
	{
		auto it = map.find(enm);
		if (it != map.end())
		{
			return cast<EnumLayout>(it->second);
		}

		EnumLayoutBuilder builder = EnumLayoutBuilder(*module);
		builder
			.Name(enm->GetName())
			.Access(enm->GetAccessModifiers())
			.BaseType(ConvertType(enm->GetBaseType()));

		for (auto& item : enm->GetItems())
		{
			builder.AddItem(item->GetName(), item->GetComputedValue());
		}

		auto res = builder.Build();
		map.insert({ enm, res });
		return res;
	}

	Backend::NamespaceLayout* ModuleBuilder::ConvertNamespace(Namespace* ns)
	{
		auto it = map.find(ns);
		if (it != map.end())
		{
			return cast<NamespaceLayout>(it->second);
		}

		NamespaceLayoutBuilder builder = NamespaceLayoutBuilder(*module);
		builder.Name(ns->GetName());

		for (auto& enm : ns->GetEnums())
		{
			builder.AddEnum(ConvertEnum(enm));
		}

		for (auto& strct : ns->GetStructs())
		{
			builder.AddStruct(ConvertStruct(strct));
		}

		for (auto& clss : ns->GetClasses())
		{
			builder.AddStruct(ConvertClass(clss));
		}

		for (auto& func : ns->GetFunctions())
		{
			builder.AddFunction(ConvertFunction(func));
		}

		for (auto& field : ns->GetFields())
		{
			builder.AddGlobalField(ConvertField(field));
		}

		for (auto& nestedNs : ns->GetNestedNamespaces())
		{
			builder.AddNestedNamespace(ConvertNamespace(nestedNs));
		}

		auto res = builder.Build();
		map.insert({ ns, res });
		return res;
	}
}