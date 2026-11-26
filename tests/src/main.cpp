#include "pch/localization.hpp"
#include "common.hpp"

int main(int argc, char** argv)
{
	SetLocale("en_US");
	TextSpan::textSpanGetSpan = [](const TextSpan& span)
	{
		return ASTContext::GetCurrentContext()->GetSourceManager().GetSpan(span);
	};
	TextSpan::textSpanGetStr = [](const TextSpan& span)
	{
		return ASTContext::GetCurrentContext()->GetSourceManager().GetSpan(span).str();
	};
	DiagnosticCode::encodeDiagnosticCode = EncodeCodeId;
	DiagnosticCode::getMessageForCode = GetMessageForCode;
	DiagnosticCode::getStringForCode = GetStringForCode;
	EnableErrorOutput = false;
	::testing::InitGoogleTest(&argc, argv);
	return RUN_ALL_TESTS();
}