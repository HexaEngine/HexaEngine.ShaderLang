#include "il_expression_builder.hpp"
#include "il/il_helper.hpp"
#include "helper.hpp"

namespace HXSL
{
	static void VecSwizzleExpr(ILContainerAdapter& builder, SwizzleDefinition* swizzle, Operand* inOp, const ILVarId& outOp)
	{
		auto baseType = swizzle->GetBasePrim();
		if (baseType->GetClass() == PrimitiveClass_Scalar)
		{
			builder.AddInstr<UnaryInstr>(OpCode_BroadcastVec, outOp, inOp);
			return;
		}

		builder.AddInstr<BinaryInstr>(OpCode_VecSwizzle, outOp, inOp, Number(swizzle->GetMask()));
	}

	bool ILExpressionBuilder::IsInlineable(Expression* expr, Operand*& opOut)
	{
		Number imm;
		if (IsImmediate(expr, imm))
		{
			opOut = context->MakeConstant(imm);
			return true;
		}
		else if (expr->GetType() == NodeType_MemberReferenceExpression)
		{
			auto m = static_cast<MemberReferenceExpression*>(expr);
			auto& var = FindVar(m);
			if (!var.IsReference())
			{
				opOut = context->MakeVariable(var);
				return true;
			}
		}
		return false;
	}

	void ILExpressionBuilder::ReadVar(Expression* target, ILVarId varOut)
	{
		bool isAddress;
		auto& var = MemberAccess(target, isAddress, varOut);
		if (var.id != varOut || var.IsReference())
		{
			AddLoadInstr(var, varOut);
		}
	}

	void ILExpressionBuilder::WriteVar(Expression* target, Operand* varsIn, ResultInstr* producer)
	{
		if (producer)
		{
			auto member = dyn_cast<MemberReferenceExpression>(target);
			auto source = dyn_cast<Variable>(varsIn);
			if (member && source && producer->GetResult() == source->varId)
			{
				auto& var = FindVar(member);
				if (!var.IsReference())
				{
					producer->SetResult(var);
					return;
				}
			}
		}
		bool isAddress;
		auto& var = MemberAccess(target, isAddress);
		AddStoreInstr(var, varsIn);
	}

	ILVariable& ILExpressionBuilder::MemberAccess(Expression* expr, bool& isAddress, ILVarId readResult)
	{
		isAddress = false;
		if (auto m = dyn_cast<MemberReferenceExpression>(expr))
		{
			return FindVar(m);
		}

		auto member = cast<MemberAccessExpression>(expr);
		auto& varId = FindVar(member);

		ILVariable* curVarId = &varId;

		auto next = member->GetNextExpression();
		while (next)
		{
			auto type = next->GetType();
			auto ref = SymbolRefHelper::GetSymbolRef(next);
			auto decl = ref->GetDeclaration();

			Variable* currentVar = context->MakeVariable(*curVarId);

			ILVariable* nextVar;
			if (auto swizzle = dyn_cast<SwizzleDefinition>(decl))
			{
				// The base register is already available. Only address operands need a load.
				if (curVarId->IsReference())
				{
					auto value = MakeTemp(swizzle->GetBasePrim()).id;
					AddInstrO<LoadInstr>(value, currentVar);
					currentVar = context->MakeVariable(value);
				}
				nextVar = readResult != INVALID_VARIABLE && !next->GetNextExpression()
					? &context->GetMetadata().GetVar(readResult)
					: &MakeTemp(next->GetInferredType());
				VecSwizzleExpr(*this, swizzle, currentVar, *nextVar);
				isAddress = false;
				goto end;
			}

			nextVar = &MakeTemp(MakeAddrType(ref->GetBaseDeclaration()));
			switch (type)
			{
			case NodeType_MemberAccessExpression:
			{
				AddInstrO<OffsetInstr>(*nextVar, currentVar, MakeFieldAccess(decl));
				isAddress = true;
			}
			break;
			case NodeType_MemberReferenceExpression:
			{
				AddInstrO<OffsetInstr>(*nextVar, currentVar, MakeFieldAccess(decl));
				isAddress = true;
				return *nextVar;
			}
			break;
			}
		end:
			curVarId = nextVar;
			next = next->GetNextExpression();
		}

		return *curVarId;
	}

	void ILExpressionBuilder::EmitCall(FunctionOverload* function, ILVarId result, const Span<Operand*>& arguments)
	{
		auto* metadata = RegFunc(function);
		auto* call = AddInstrO<CallInstr>(result, metadata, arguments.size());
		for (size_t i = 0; i < arguments.size(); ++i)
		{
			call->GetArgument(i) = arguments[i];
		}
		metadata->AddCallSite(call);
	}

	void ILExpressionBuilder::OperatorCall(OperatorOverload* op, Operand* left, Operand* right, ILVarId result)
	{
		if ((op->GetOperatorFlags() & OperatorFlags_Intrinsic) != 0)
		{
			auto prim = cast<Primitive>(op->GetParent());
			bool vec = prim->GetClass() == PrimitiveClass_Vector;
			AddInstr<BinaryInstr>(vec ? OperatorToVecOpCode(op->GetOperator(), prim->GetRows()) : OperatorToOpCode(op->GetOperator()), result, left, right);
		}
		else
		{
			Operand* arguments[] = { left, right };
			EmitCall(op, result, { arguments, 2 });
		}
	}

	ILVarId ILExpressionBuilder::TraverseExpression(Expression* expression, ILVarId outOperand)
	{
		if (!expression || !expression->GetInferredType())
		{
			return INVALID_VARIABLE;
		}

		auto outOp = outOperand != INVALID_VARIABLE ? outOperand : MakeTemp(expression->GetInferredType());

		PushFrame({ expression, outOp });

		while (!stack.empty())
		{
			PopFrame();
			auto expr = currentFrame.expression;

			auto type = expr->GetType();
			switch (type)
			{
			case NodeType_EmptyExpression:
				break;

			case NodeType_BinaryExpression:
			{
				auto binary = static_cast<BinaryExpression*>(expr);
				auto left = binary->GetLeft();
				auto right = binary->GetRight();

				Operand* imm0; Operand* imm1;
				bool isImm0 = IsInlineable(left, imm0);
				bool isImm1 = IsInlineable(right, imm1);
				if (isImm0 && !isImm1 && isa<Variable>(imm0))
				{
					isImm0 = false;
				}

				if (currentFrame.state || isImm0 && isImm1)
				{
					Operand* leftOp = isImm0 ? imm0 : currentFrame.leftRegister;
					Operand* rightOp = isImm1 ? imm1 : currentFrame.rightRegister;
					OperatorCall(binary, leftOp, rightOp, currentFrame.outRegister);
				}
				else
				{
					currentFrame.state++;
					currentFrame.leftRegister = isImm0 ? nullptr : context->MakeVariable(MakeTemp(left->GetInferredType()));
					currentFrame.rightRegister = isImm1 ? nullptr : context->MakeVariable(MakeTemp(right->GetInferredType()));
					PushFrame(currentFrame);

					if (!isImm1)
					{
						PushFrame({ right, currentFrame.rightRegister->varId });
					}

					if (!isImm0)
					{
						PushFrame({ left, currentFrame.leftRegister->varId });
					}
				}
			}
			break;
			case NodeType_LiteralExpression:
			{
				auto literal = static_cast<LiteralExpression*>(expr);
				auto& token = literal->GetLiteral();
				if (token.isNumeric())
				{
					auto num = token.Numeric;
					AddInstrO<MoveInstr>(currentFrame.outRegister, num);
				}
				else if (token.isBool())
				{
					bool value = token.Value == Keyword_True;
					AddInstr<BinaryInstr>(OpCode_Equal, currentFrame.outRegister, Number(value), Number(true));
				}
				else
				{
					HXSL_ASSERT(false, "Invalid token as constant expression, this should never happen.");
				}
			}
			break;

			case NodeType_PrefixExpression:
			{
				auto pref = cast<PrefixExpression>(expr);
				auto operand = pref->GetOperand();
				auto operator_ = pref->GetOperator();

				Operand* imm;
				bool isImm = IsInlineable(operand, imm);

				Variable* operandReg = nullptr;
				if (!isImm)
				{
					if (currentFrame.state == 0)
					{
						currentFrame.rightRegister = context->MakeVariable(MakeTemp(operand->GetInferredType()));
						currentFrame.state = 1;
						PushCurrent();
						PushFrame({ operand, currentFrame.rightRegister->varId });
						break;
					}
					operandReg = currentFrame.rightRegister;
				}

				Operand* ilOperand = isImm ? imm : operandReg;

				auto op = static_cast<OperatorOverload*>(pref->GetOperatorSymbolRef()->GetDeclaration());
				if ((op->GetOperatorFlags() & OperatorFlags_Intrinsic) != 0)
				{
					if (operator_ == Operator_Increment)
					{
						AddInstr<BinaryInstr>(OpCode_Add, currentFrame.outRegister, ilOperand, Number(1));
						WriteVar(operand, context->MakeVariable(currentFrame.outRegister));
					}
					else if (operator_ == Operator_Decrement)
					{
						AddInstr<BinaryInstr>(OpCode_Subtract, currentFrame.outRegister, ilOperand, Number(1));
						WriteVar(operand, context->MakeVariable(currentFrame.outRegister));
					}
					else if (operator_ == Operator_Add)
					{
						AddInstrO<MoveInstr>(currentFrame.outRegister, ilOperand);
					}
					else
					{
						AddInstr<UnaryInstr>(operator_ == Operator_Subtract ? OpCode_Negate : OperatorToOpCode(operator_),
							currentFrame.outRegister, ilOperand);
					}
				}
				else
				{
					Operand* arguments[] = { ilOperand };
					EmitCall(op, currentFrame.outRegister, { arguments, 1 });
					if (operator_ == Operator_Increment || operator_ == Operator_Decrement)
					{
						WriteVar(operand, context->MakeVariable(currentFrame.outRegister));
					}
				}
			}
			break;
			case NodeType_PostfixExpression:
			{
				auto pref = cast<PostfixExpression>(expr);
				auto operand = pref->GetOperand();
				auto operator_ = pref->GetOperator();

				ReadVar(operand, currentFrame.outRegister);

				auto op = static_cast<OperatorOverload*>(pref->GetOperatorSymbolRef()->GetDeclaration());
				if ((op->GetOperatorFlags() & OperatorFlags_Intrinsic) != 0)
				{
					auto temp = MakeTemp(operand->GetInferredType()).id;
					auto opcode = operator_ == Operator_Increment ? OpCode_Add : OpCode_Subtract;
					auto producer = AddInstr<BinaryInstr>(opcode, temp, currentFrame.outRegister, Number(1));
					WriteVar(operand, context->MakeVariable(temp), producer);
				}
				else
				{
					auto updated = MakeTemp(operand->GetInferredType()).id;
					Operand* arguments[] = { context->MakeVariable(currentFrame.outRegister) };
					EmitCall(op, updated, { arguments, 1 });
					WriteVar(operand, context->MakeVariable(updated));
				}
			}
			break;

			case NodeType_FunctionCallExpression:
			{
				auto funcCall = static_cast<FunctionCallExpression*>(expr);
				auto overload = cast<FunctionOverload>(funcCall->GetSymbolRef()->GetDeclaration());
				auto returnType = overload->GetReturnType();
				auto parameters = funcCall->GetParameters();
				auto& arguments = currentFrame.callArguments;
				if (currentFrame.state == 0 && funcCall->IsConstructorCall() && !container.empty())
				{
					if (auto* alloc = dyn_cast<StackAllocInstr>(&container.back()))
					{
						arguments.push_back(context->MakeVariable(alloc->GetResult()));
					}
				}

				bool deferred = false;
				while (currentFrame.state < parameters.size())
				{
					auto* operand = parameters[currentFrame.state++]->GetExpression();
					Number imm;
					if (IsImmediate(operand, imm))
					{
						arguments.push_back(context->MakeConstant(imm));
						continue;
					}

					auto temp = MakeTemp(operand->GetInferredType()).id;
					arguments.push_back(context->MakeVariable(temp));
					if (auto* member = dyn_cast<MemberReferenceExpression>(operand))
					{
						// Capture the argument before a later expression can change it.
						AddInstrO<MoveInstr>(temp, FindVar(member));
						continue;
					}

					stack.push(std::move(currentFrame));
					PushFrame({ operand, temp });
					deferred = true;
					break;
				}
				if (deferred) break;

				auto dst = returnType != nullptr && !expr->IsVoidType() ? currentFrame.outRegister : INVALID_VARIABLE;
				EmitCall(overload, dst, { arguments.data(), arguments.size() });
			}
			break;
			case NodeType_MemberReferenceExpression:
			case NodeType_MemberAccessExpression:
				ReadVar(expr, currentFrame.outRegister);
				break;
			case NodeType_CastExpression:
			{
				auto castExpr = static_cast<CastExpression*>(expr);
				auto operand = castExpr->GetOperand();

				Operand* imm;
				bool isImm = IsInlineable(operand, imm);

				if (currentFrame.state || isImm)
				{
					auto ilOperand = isImm ? imm : currentFrame.rightRegister;

					auto op = cast<OperatorOverload>(castExpr->GetOperatorSymbolRef()->GetDeclaration());

					if ((op->GetOperatorFlags() & OperatorFlags_Intrinsic) != 0)
					{
						AddInstr<UnaryInstr>(OpCode_Cast, currentFrame.outRegister, ilOperand);
					}
					else
					{
						Operand* arguments[] = { ilOperand };
						EmitCall(op, currentFrame.outRegister, { arguments, 1 });
					}
				}
				else
				{
					currentFrame.rightRegister = context->MakeVariable(MakeTemp(operand->GetInferredType()));
					currentFrame.state++;
					PushFrame(currentFrame);
					PushFrame({ operand, currentFrame.rightRegister->varId });
				}
			}
			break;
			case NodeType_AssignmentExpression:
			{
				auto assign = static_cast<AssignmentExpression*>(expr);
				auto target = assign->GetTarget();
				auto operand = assign->GetExpression();

				Operand* imm;
				bool isImm = IsInlineable(operand, imm);

				if (currentFrame.state || isImm)
				{
					auto value = isImm ? imm : currentFrame.leftRegister;
					if (auto variable = dyn_cast<Variable>(value))
					{
						// Each instruction needs a separate variable operand for SSA renaming.
						WriteVar(target, context->MakeVariable(variable->varId));
						AddInstrO<MoveInstr>(currentFrame.outRegister, variable->varId);
					}
					else
					{
						WriteVar(target, value);
						AddInstrO<MoveInstr>(currentFrame.outRegister, value);
					}
				}
				else
				{
					currentFrame.leftRegister = context->MakeVariable(MakeTemp(operand->GetInferredType()));
					currentFrame.state++;
					PushCurrent();
					PushFrame({ operand, currentFrame.leftRegister->varId });
				}
			}
			break;
			case NodeType_CompoundAssignmentExpression:
			{
				auto assign = static_cast<CompoundAssignmentExpression*>(expr);
				auto target = assign->GetTarget();
				auto operand = assign->GetExpression();

				Operand* imm;
				bool isImm = IsInlineable(operand, imm);
				if (isImm || currentFrame.state == 0)
				{
					currentFrame.leftRegister = context->MakeVariable(MakeTemp(operand->GetInferredType()));
					ReadVar(target, currentFrame.leftRegister->varId);
				}

				if (currentFrame.state || isImm)
				{
					auto targetOp = currentFrame.outRegister;
					auto leftOp = currentFrame.leftRegister;
					auto rightOp = isImm ? imm : currentFrame.rightRegister;

					auto op = cast<OperatorOverload>(assign->GetOperatorSymbolRef()->GetDeclaration());
					OperatorCall(op, leftOp, rightOp, targetOp);

					WriteVar(target, context->MakeVariable(targetOp));
				}
				else
				{
					currentFrame.state++;
					currentFrame.rightRegister = context->MakeVariable(MakeTemp(operand->GetInferredType()));
					PushCurrent();
					PushFrame({ operand, currentFrame.rightRegister->varId });
				}
			}
			break;
			case NodeType_TernaryExpression:
			{
				auto ternary = static_cast<TernaryExpression*>(expr);

				if (currentFrame.state == 1)
				{
					currentFrame.label = MakeJumpLocation();
					AddInstrNO<JumpInstr>(OpCode_JumpZero, currentFrame.label, currentFrame.leftRegister);

					currentFrame.state++;
					PushCurrent();
					PushFrame({ ternary->GetTrueBranch(), currentFrame.outRegister });
				}
				else if (currentFrame.state == 2)
				{
					auto endLoc = MakeJumpLocation();
					AddInstrNO<JumpInstr>(OpCode_Jump, endLoc);

					SetLocation(currentFrame.label);
					currentFrame.label = endLoc;

					currentFrame.state++;
					PushCurrent();
					PushFrame({ ternary->GetFalseBranch(), currentFrame.outRegister });
				}
				else if (currentFrame.state == 3)
				{
					SetLocation(currentFrame.label);
				}
				else
				{
					currentFrame.state++;
					auto* condition = ternary->GetCondition();
					currentFrame.leftRegister = context->MakeVariable(MakeTemp(condition->GetInferredType()));
					PushCurrent();
					PushFrame({ condition, currentFrame.leftRegister->varId });
				}
			}
			break;
			case NodeType_IndexerAccessExpression:
				break;
			case NodeType_InitializationExpression:
				break;
			default:
				break;
			}
		}

		return outOp;
	}
}