#pragma once
#include "ShaderGraphEditor.h"
#include "VisualScriptJson.h"
namespace ShaderGraphGroups {
VisualScriptJson::JsonValue Write(const std::vector<ShaderGraphEditor::CommentFrame>& frames);
bool Read(const VisualScriptJson::JsonValue& json,
          std::vector<ShaderGraphEditor::CommentFrame>& frames, std::string& error);
} // namespace ShaderGraphGroups
