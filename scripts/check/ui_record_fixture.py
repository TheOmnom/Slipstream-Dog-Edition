"""Compile production UI pool/list/snapshot methods against CPU Vulkan sinks.

Only the device/texture host and RmlUi value types are substituted. State, handle
validation, pool allocation, capture, retention, snapshot and collection come from
llrmluivk.cpp, including their failure paths. No GPU library/device or viewer build.
"""
from pathlib import Path


def fixture(root, source=None):
    if source is None:
        source = (Path(root) / "indra/newview/vkgfx/llrmluivk.cpp").read_text()
    state = source[source.index("struct LLRmlUiVK::State\n"):source.index("\nLLRmlUiVK::State::~State()")]
    state = state.replace("std::array<Texture, kTextures>", "CountingArray<Texture, kTextures>")
    chunks = [source[source.index("constexpr uint32_t kGeometry"):source.index("// Stage and access scope")]]
    for first, last in [
        ("uint32_t LLRmlUiVK::State::allocate(", "bool LLRmlUiVK::State::pipelines("),
        ("void LLRmlUiVK::collect(", "Rml::TextureHandle LLRmlUiVK::GenerateTexture("),
        ("Rml::TextureHandle LLRmlUiVK::externalTexture(", "void LLRmlUiVK::setNamedTextureSource("),
        ("Rml::TextureHandle LLRmlUiVK::createAtlas(", "Rml::TextureHandle LLRmlUiVK::LoadTexture("),
        ("void LLRmlUiVK::ReleaseTexture(", "Rml::LayerHandle LLRmlUiVK::PushLayer("),
    ]:
        chunks.append(source[source.index(first):source.index(last)])
    # The first range includes snapshot's function-try-block and immutable descriptor writes.
    stub = (Path(root) / "scripts/check/ui_record_fixture.cpp.in").read_text()
    return stub.replace("// PRODUCTION_CONSTANTS", chunks[0]).replace("// PRODUCTION_STATE", state).replace(
        "// PRODUCTION_METHODS", "\n".join(chunks[1:]))
