#ifndef STATEMENTS_HPP
#define STATEMENTS_HPP

#include "ast_base.hpp"
#include "symbol_base.hpp"
#include "interfaces.hpp"
#include "attributes.hpp"
#include "expressions.hpp"

namespace HXSL
{
	class StatementContainer : public ASTNode, public TrailingObjects<StatementContainer, ASTNode*>
	{
	protected:
		TrailingObjStorage<StatementContainer, uint32_t> storage;

		StatementContainer(const TextSpan& span, NodeType type, bool isExtern = false) : ASTNode(span, type, isExtern) {}

	public:
		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetStatements, 0, storage);
	};

	class BlockStatement : public ASTNode, public TrailingObjects<StatementContainer, ASTNode*>
	{
		friend class ASTContext;
	private:
		TrailingObjStorage<BlockStatement, uint32_t> storage;

		BlockStatement(const TextSpan& span)
			: ASTNode(span, NodeType_BlockStatement)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_BlockStatement;
		static BlockStatement* Create(const TextSpan& span, const Span<ASTNode*>& statements);

		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetStatements, 0, storage);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "]";
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};

	class BodyStatement : public ASTNode
	{
	protected:
		BlockStatement* body;

		BodyStatement(const TextSpan& span, NodeType type, bool isExtern = false)
			: ASTNode(span, type, isExtern), body(nullptr)
		{
		}

		BodyStatement(const TextSpan& span, NodeType type, BlockStatement* body)
			: ASTNode(span, type, false),
			body(body)
		{
			REGISTER_CHILD(body);
		}

	public:
		BlockStatement* GetBody() const noexcept
		{
			return body;
		}

		void SetBody(BlockStatement* value) noexcept
		{
			UnregisterChild(body); body = value; RegisterChild(body);
		}

		BlockStatement*& GetBodyMut() noexcept
		{
			return body;
		};
	};

	class ConditionalStatement : public BodyStatement, public IHasExpressions
	{
	protected:
		Expression* condition;

		ConditionalStatement(const TextSpan& span, NodeType type, bool isExtern = false)
			: BodyStatement(span, type, isExtern), condition(nullptr)
		{
		}

		ConditionalStatement(const TextSpan& span, NodeType type, Expression* condition, BlockStatement* body)
			: BodyStatement(span, type, body),
			condition(condition)
		{
			REGISTER_CHILD(condition);
		}

	public:
		DEFINE_GET_SET_MOVE_CHILD(Expression*, Condition, condition);

		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class DeclarationStatement : public SymbolDef, public IHasExpressions
	{
		friend class ASTContext;
	private:
		StorageClass storageClass;
		SymbolRef* symbol;
		Expression* initializer;

		DeclarationStatement(const TextSpan& span, IdentifierInfo* name, SymbolRef* symbol, StorageClass storageClass, Expression* initializer)
			: SymbolDef(span, ID, name),
			storageClass(storageClass),
			symbol(symbol),
			initializer(initializer)
		{
			REGISTER_CHILD(initializer);
		}

	public:
		static constexpr NodeType ID = NodeType_DeclarationStatement;
		static DeclarationStatement* Create(const TextSpan& span, IdentifierInfo* name, SymbolRef* symbol, StorageClass storageClass, Expression* initializer);

		SymbolRef* GetSymbolRef()
		{
			return symbol;
		}

		SymbolDef* GetDeclaredType() const noexcept
		{
			return symbol->GetDeclaration();
		}

		const StorageClass& GetStorageClass() const noexcept
		{
			return storageClass;
		}

		DEFINE_GETTER_SETTER_PTR(SymbolRef*, Symbol, symbol);
		DEFINE_GET_SET_MOVE_CHILD(Expression*, Initializer, initializer);

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class AssignmentStatement : public ASTNode, public IHasExpressions
	{
		friend class ASTContext;
	private:

	protected:
		AssignmentExpression* expr;

		AssignmentStatement(const TextSpan& span, NodeType type, AssignmentExpression* expr)
			: ASTNode(span, type),
			expr(expr)
		{
			REGISTER_CHILD(expr);
		}

	public:
		static constexpr NodeType ID = NodeType_AssignmentStatement;
		static AssignmentStatement* Create(const TextSpan& span, Expression* target, Expression* expression);

		AssignmentExpression* GetAssignmentExpression() const noexcept
		{
			return expr;
		}

		Expression* GetTarget() const noexcept
		{
			return expr->GetTarget();
		}

		void SetTarget(Expression* value) noexcept
		{
			expr->SetTarget(value);
		}

		Expression* GetExpression() const noexcept
		{
			return expr->GetExpression();
		}

		void SetExpression(Expression* value) noexcept
		{
			expr->SetExpression(value);
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class CompoundAssignmentStatement : public AssignmentStatement
	{
		friend class ASTContext;
	private:
		CompoundAssignmentStatement(const TextSpan& span, Operator op, CompoundAssignmentExpression* expression)
			: AssignmentStatement(span, ID, expression)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_CompoundAssignmentStatement;
		static CompoundAssignmentStatement* Create(const TextSpan& span, Operator op, Expression* target, Expression* expression);

		const Operator& GetOperator() const noexcept
		{
			return expr->GetOperator();
		}

		void SetOperator(const Operator& value) noexcept
		{
			expr->SetOperator(value);
		}
	};

	class ExpressionStatement : public ASTNode, public IHasExpressions
	{
		friend class ASTContext;
	private:
		Expression* expression;

		ExpressionStatement(const TextSpan& span, Expression* expression)
			: ASTNode(span, ID),
			expression(expression)
		{
			REGISTER_CHILD(expression);
		}

	public:
		static constexpr NodeType ID = NodeType_ExpressionStatement;
		static ExpressionStatement* Create(const TextSpan& span, Expression* expression);

		DEFINE_GET_SET_MOVE_CHILD(Expression*, Expression, expression);

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class ReturnStatement : public ASTNode, public IHasExpressions
	{
		friend class ASTContext;
	private:
		Expression* returnValueExpression;

		ReturnStatement(const TextSpan& span, Expression* returnValueExpression)
			: ASTNode(span, ID),
			returnValueExpression(returnValueExpression)
		{
			REGISTER_CHILD(returnValueExpression);
		}

	public:
		static constexpr NodeType ID = NodeType_ReturnStatement;
		static ReturnStatement* Create(const TextSpan& span, Expression* returnValueExpression);

		DEFINE_GET_SET_MOVE_CHILD(Expression*, ReturnValueExpression, returnValueExpression)

			void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class ElseStatement : public BodyStatement
	{
		friend class ASTContext;
	private:
		ElseStatement(const TextSpan& span, BlockStatement* body)
			: BodyStatement(span, ID, body)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_ElseStatement;
		static ElseStatement* Create(const TextSpan& span, BlockStatement* body);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "]";
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};

	class ElseIfStatement : public ConditionalStatement
	{
		friend class ASTContext;
	private:
		ElseIfStatement(const TextSpan& span, Expression* condition, BlockStatement* body)
			: ConditionalStatement(span, ID, condition, body)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_ElseIfStatement;
		static ElseIfStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Condition: " + condition->GetSpan().str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};

	class IfStatement : public ConditionalStatement, public TrailingObjects<IfStatement, ElseIfStatement*, AttributeDecl*>
	{
		friend class ASTContext;
	private:
		ElseStatement* elseStatement;
		TrailingObjStorage<IfStatement, uint32_t> storage;

		IfStatement(const TextSpan& span, Expression* condition, BlockStatement* body, ElseStatement* elseStatement)
			: ConditionalStatement(span, ID, condition, body),
			elseStatement(elseStatement)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_IfStatement;
		static IfStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body, const Span<ElseIfStatement*>& elseIfStatements, ElseStatement* elseStatement, const Span<AttributeDecl*>& attributes);
		static IfStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body, uint32_t numElseIfStatements, ElseStatement* elseStatement, uint32_t numAttributes);

		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetElseIfStatements, 0, storage);
		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetAttributes, 1, storage);

		DEFINE_GET_SET_MOVE_CHILD(ElseStatement*, ElseStatement, elseStatement);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Condition: " + condition->GetSpan().str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};

	class CaseStatement : public ASTNode, public IHasExpressions, public TrailingObjects<CaseStatement, ASTNode*>
	{
		friend class ASTContext;
	private:
		Expression* expression;
		TrailingObjStorage<CaseStatement, uint32_t> storage;

		CaseStatement(const TextSpan& span, Expression* expression)
			: ASTNode(span, ID),
			expression(expression)
		{
			REGISTER_CHILD(expression);
		}

	public:
		static constexpr NodeType ID = NodeType_CaseStatement;
		static CaseStatement* Create(const TextSpan& span, Expression* expression, const Span<ASTNode*>& statements);
		static CaseStatement* Create(const TextSpan& span, Expression* expression, uint32_t numStatements);

		DEFINE_GET_SET_MOVE_CHILD(Expression*, Expression, expression);
		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetStatements, 0, storage);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Header: " + expression->GetSpan().str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class DefaultCaseStatement : public StatementContainer
	{
		friend class ASTContext;
	private:
		DefaultCaseStatement(const TextSpan& span)
			: StatementContainer(span, ID)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_DefaultCaseStatement;
		static DefaultCaseStatement* Create(const TextSpan& span, const Span<ASTNode*>& statements);
		static DefaultCaseStatement* Create(const TextSpan& span, uint32_t numStatements);

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};

	class SwitchStatement : public ASTNode, public IHasExpressions, public TrailingObjects<SwitchStatement, CaseStatement*, AttributeDecl*>
	{
		friend class ASTContext;
	private:
		Expression* expression;
		DefaultCaseStatement* defaultCase;
		TrailingObjStorage<SwitchStatement, uint32_t> storage;

		SwitchStatement(const TextSpan& span, Expression* expression, DefaultCaseStatement* defaultCase)
			: ASTNode(span, ID),
			expression(expression),
			defaultCase(defaultCase)
		{
			REGISTER_CHILD(expression);
			REGISTER_CHILD(defaultCase);
		}

	public:
		static constexpr NodeType ID = NodeType_SwitchStatement;
		static SwitchStatement* Create(const TextSpan& span, Expression* expression, const Span<CaseStatement*>& cases, DefaultCaseStatement* defaultCase, const Span<AttributeDecl*>& attributes);
		static SwitchStatement* Create(const TextSpan& span, Expression* expression, uint32_t numCases, DefaultCaseStatement* defaultCase, uint32_t numAttributes);

		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetCases, 0, storage);
		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetAttributes, 1, storage);

		DEFINE_GET_SET_MOVE_CHILD(Expression*, Expression, expression);

		DEFINE_GET_SET_MOVE_CHILD(DefaultCaseStatement*, DefaultCase, defaultCase);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Header: " + expression->GetSpan().str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class ForStatement : public ConditionalStatement, public TrailingObjects<ForStatement, AttributeDecl*>
	{
		friend class ASTContext;
	private:
		ASTNode* init;
		Expression* iteration;
		TrailingObjStorage<ForStatement, uint32_t> storage;

		ForStatement(const TextSpan& span, ASTNode* init, Expression* condition, Expression* iteration, BlockStatement* body)
			: ConditionalStatement(span, ID, condition, body),
			init(init),
			iteration(iteration)
		{
			REGISTER_CHILD(init);
			REGISTER_CHILD(iteration);
		}

	public:
		static constexpr NodeType ID = NodeType_ForStatement;
		static ForStatement* Create(const TextSpan& span, ASTNode* init, Expression* condition, Expression* iteration, BlockStatement* body, const Span<AttributeDecl*>& attributes);
		static ForStatement* Create(const TextSpan& span, ASTNode* init, Expression* condition, Expression* iteration, BlockStatement* body, uint32_t numAttributes);

		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetAttributes, 0, storage);

		DEFINE_GET_SET_MOVE_CHILD(ASTNode*, Init, init);
		DEFINE_GET_SET_MOVE_CHILD(Expression*, Iteration, iteration);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Header: " + init->GetSpan().merge(condition->GetSpan()).merge(iteration->GetSpan()).str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
		void ForEachExpr(ExprChildCallback cb, void* userdata);
		void ForEachExpr(ExprConstChildCallback cb, void* userdata) const;
	};

	class BreakStatement : public ASTNode
	{
		friend class ASTContext;
	private:
		BreakStatement(const TextSpan& span)
			: ASTNode(span, ID)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_BreakStatement;
		static BreakStatement* Create(const TextSpan& span);

		void ForEachChild(ASTChildCallback cb, void* userdata) {}
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const {}
	};

	class ContinueStatement : public ASTNode
	{
		friend class ASTContext;
	private:
		ContinueStatement(const TextSpan& span)
			: ASTNode(span, ID)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_ContinueStatement;
		static ContinueStatement* Create(const TextSpan& span);

		void ForEachChild(ASTChildCallback cb, void* userdata) {}
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const {}
	};

	class DiscardStatement : public ASTNode
	{
		friend class ASTContext;
	private:
		DiscardStatement(const TextSpan& span)
			: ASTNode(span, ID)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_DiscardStatement;
		static DiscardStatement* Create(const TextSpan& span);

		void ForEachChild(ASTChildCallback cb, void* userdata) {}
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const {}
	};

	class WhileStatement : public ConditionalStatement, public TrailingObjects<WhileStatement, AttributeDecl*>
	{
		friend class ASTContext;
	private:
		TrailingObjStorage<WhileStatement, uint32_t> storage;

		WhileStatement(const TextSpan& span, Expression* condition, BlockStatement* body)
			: ConditionalStatement(span, ID, condition, body)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_WhileStatement;
		static WhileStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body, const Span<AttributeDecl*>& attributes);
		static WhileStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body, uint32_t numAttributes);

		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetAttributes, 0, storage);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Condition: " + condition->GetSpan().str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};

	class DoWhileStatement : public ConditionalStatement, public TrailingObjects<WhileStatement, AttributeDecl*>
	{
		friend class ASTContext;
	private:
		TrailingObjStorage<DoWhileStatement, uint32_t> storage;

		DoWhileStatement(const TextSpan& span, Expression* condition, BlockStatement* body)
			: ConditionalStatement(span, ID, condition, body)
		{
		}

	public:
		static constexpr NodeType ID = NodeType_DoWhileStatement;
		static DoWhileStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body, const Span<AttributeDecl*>& atttributes);
		static DoWhileStatement* Create(const TextSpan& span, Expression* condition, BlockStatement* body, uint32_t numAttributes);

		DEFINE_TRAILING_OBJ_SPAN_GETTER(GetAttributes, 0, storage);

		std::string DebugName() const
		{
			std::ostringstream oss;
			oss << "[" << ToString(type) << "] Condition: " + condition->GetSpan().str();
			return oss.str();
		}

		void ForEachChild(ASTChildCallback cb, void* userdata);
		void ForEachChild(ASTConstChildCallback cb, void* userdata) const;
	};
}

#endif