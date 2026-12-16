#include "spirv_glsl.h"

#include "spirv_glsl.hpp"

#include <algorithm>
#include <regex>
#include <unordered_map>
#include <cstdlib>
#include <string_view>

namespace dkvk {

namespace {

using spirv_cross::CompilerGLSL;
using spirv_cross::Resource;
using spirv_cross::SmallVector;

/// The resources in order of set and binding, so the same shader always gets the same slots.
std::vector<Resource> Sorted(const CompilerGLSL& c, const SmallVector<Resource>& in) {
  std::vector<Resource> out(in.begin(), in.end());
  std::sort(out.begin(), out.end(), [&](const Resource& a, const Resource& b) {
    auto key = [&](const Resource& r) {
      return c.get_decoration(r.id, spv::DecorationDescriptorSet) << 16 | c.get_decoration(r.id, spv::DecorationBinding);
    };
    return key(a) < key(b);
  });
  return out;
}

/// uam wants the members of a block in the order of their offsets. They're used by name, so their lines can move.
std::string SortMembers(const std::string& source) {
  constexpr std::string_view kMember = "    layout(offset = ";
  std::string out;
  std::vector<std::pair<unsigned long, std::string_view>> members;
  auto flush = [&] {
    std::stable_sort(members.begin(), members.end(), [](auto& a, auto& b) { return a.first < b.first; });
    for (auto& m : members) out.append(m.second);
    members.clear();
  };
  for (std::string_view rest = source; !rest.empty();) {
    const std::string_view line = rest.substr(0, std::min(rest.find('\n'), rest.size() - 1) + 1);
    rest.remove_prefix(line.size());
    if (line.starts_with(kMember)) {
      members.emplace_back(strtoul(line.data() + kMember.size(), nullptr, 10), line);
    } else {
      flush();
      out.append(line);
    }
  }
  flush();
  return out;
}

/// Xenia's translator samples with explicit gradients, and most of them are only the coordinate's own (coarse) ones,
/// scaled by the fetch's LOD bias: `vec2 a = dFdxCoarse(u) * s; vec2 b = dFdyCoarse(u) * s; textureGrad(t, c, a, b)`.
/// That is a plain sample with a bias of log2(s), and Maxwell samples with explicit gradients several times slower.
/// Only where the gradients are those of the coordinate passed (the same variable, or its two numbers and a layer).
std::string ImplicitGradients(const std::string& source) {
  static const std::regex kGradient(R"((?:vec[23]) (_\w+) = dFd([xy])Coarse\((_\w+)\)(?: \* (_\w+))?;)");
  // A sampled vec3 is often made of the two numbers the gradients' vec2 was made of, and the layer
  static const std::regex kPair(R"(vec2 (_\w+) = vec2\((_\w+), (_\w+)\);)");
  static const std::regex kCoordinate(R"(vec3 (_\w+) = vec3\((_\w+), (_\w+), [^;]+\);)");
  static const std::regex kSample(R"(textureGrad\((\w+), (_\w+), (_\w+), (_\w+)\))");
  struct Gradient {
    char axis;
    std::string of, scale;
  };
  std::unordered_map<std::string, Gradient> gradients;
  for (std::sregex_iterator it(source.begin(), source.end(), kGradient), end; it != end; ++it) {
    gradients[(*it)[1]] = {(*it)[2].str()[0], (*it)[3], (*it)[4]};
  }
  if (gradients.empty()) {
    return source;
  }
  std::unordered_map<std::string, std::string> pairs, coordinates;  // "a,b" -> the vec2; a vec3 -> the vec2 in it
  for (std::sregex_iterator it(source.begin(), source.end(), kPair), end; it != end; ++it) {
    pairs[(*it)[2].str() + "," + (*it)[3].str()] = (*it)[1];
  }
  for (std::sregex_iterator it(source.begin(), source.end(), kCoordinate), end; it != end; ++it) {
    if (const auto pair = pairs.find((*it)[2].str() + "," + (*it)[3].str()); pair != pairs.end()) {
      coordinates[(*it)[1]] = pair->second;
    }
  }
  std::string out;
  out.reserve(source.size());
  auto last = source.cbegin();
  for (std::sregex_iterator it(source.begin(), source.end(), kSample), end; it != end; ++it) {
    const auto& m = *it;
    out.append(last, m[0].first);
    last = m[0].second;
    const auto x = gradients.find(m[3]), y = gradients.find(m[4]);
    const std::string coordinate = m[2];
    const auto from = coordinates.find(coordinate);
    const std::string& base = from != coordinates.end() ? from->second : coordinate;
    if (x != gradients.end() && y != gradients.end() && x->second.axis == 'x' && y->second.axis == 'y' &&
        x->second.of == y->second.of && x->second.scale == y->second.scale && (x->second.of == coordinate || x->second.of == base)) {
      out += "texture(" + m[1].str() + ", " + coordinate;
      out += x->second.scale.empty() ? ")" : ", log2(" + x->second.scale + "))";
    } else {
      out.append(m[0].first, m[0].second);
    }
  }
  out.append(last, source.cend());
  return out;
}

/// SPIRV-Cross with the changes for uam and Maxwell.
class Compiler final : public CompilerGLSL {
 public:
  using CompilerGLSL::CompilerGLSL;

  bool divides = false;

 protected:
  /// Maxwell's min and max return the operand that isn't NaN, so they need no checks.
  void emit_glsl_op(uint32_t type, uint32_t id, uint32_t op, const uint32_t* args, uint32_t count) override {
    switch (op) {
      case GLSLstd450NMin: op = GLSLstd450FMin; break;
      case GLSLstd450NMax: op = GLSLstd450FMax; break;
      case GLSLstd450NClamp: op = GLSLstd450FClamp; break;
      default: break;
    }
    CompilerGLSL::emit_glsl_op(type, id, op, args, count);
  }

  /// uam divides whole numbers as floats and can be one off, except by constants.
  void emit_instruction(const spirv_cross::Instruction& instruction) override {
    const auto op = static_cast<spv::Op>(instruction.op);
    if (op == spv::OpUDiv || op == spv::OpUMod) {
      const uint32_t* args = stream(instruction);
      if (!maybe_get<spirv_cross::SPIRConstant>(args[3])) {
        if (!divides) {
          divides = true;
          add_header_line(
              "uint dkDiv(uint a, uint b) { uint q = uint(float(a) / float(b)); uint r = a - q * b; "
              "return r > 0x7FFFFFFFu ? q - 1u : (r >= b ? q + 1u : q); }");
          add_header_line("uint dkMod(uint a, uint b) { return a - dkDiv(a, b) * b; }");
          add_header_line("uvec2 dkDiv(uvec2 a, uvec2 b) { return uvec2(dkDiv(a.x, b.x), dkDiv(a.y, b.y)); }");
          add_header_line("uvec2 dkMod(uvec2 a, uvec2 b) { return a - dkDiv(a, b) * b; }");
          force_recompile();
        }
        emit_binary_func_op(args[0], args[1], args[2], args[3], op == spv::OpUDiv ? "dkDiv" : "dkMod");
        return;
      }
    }
    CompilerGLSL::emit_instruction(instruction);
  }
};

}  // namespace

bool ToGlsl(const uint32_t* spirv, size_t words, const char* entry, GlslShader& out, std::string& error,
            bool vulkan) try {
  Compiler c(spirv, words);
  for (const auto& e : c.get_entry_points_and_stages()) {
    if (e.name == entry) {
      c.set_entry_point(e.name, e.execution_model);
    }
  }

  CompilerGLSL::Options options;
  options.version = 460;
  options.es = false;
  options.vulkan_semantics = vulkan;
  options.separate_shader_objects = true;
  options.emit_push_constant_as_uniform_buffer = true;
  options.emit_line_directives = false;
  c.set_common_options(options);

  if (vulkan) {
    out.source = c.compile();
    if (c.get_execution_model() == spv::ExecutionModelFragment) {
      out.source = ImplicitGradients(out.source);
    }
    return true;
  }
  const auto active = c.get_active_interface_variables();
  const auto resources = c.get_shader_resources(active);

  auto add = [&](const SmallVector<Resource>& list, Slot kind, uint8_t& next) {
    for (const Resource& r : Sorted(c, list)) {
      SlotUse use{kind, next++, static_cast<uint8_t>(c.get_decoration(r.id, spv::DecorationDescriptorSet)),
                  static_cast<uint8_t>(c.get_decoration(r.id, spv::DecorationBinding))};
      c.unset_decoration(r.id, spv::DecorationDescriptorSet);
      c.set_decoration(r.id, spv::DecorationBinding, use.slot);
      out.slots.push_back(use);
    }
  };

  uint8_t uniforms = 0, storage = 0, textures = 0, images = 0;

  // Textures first: combining a texture with its sampler reads their original set and binding
  const spirv_cross::VariableID dummy = c.build_dummy_sampler_for_combined_images();
  c.build_combined_image_samplers();
  for (const auto& combined : c.get_combined_image_samplers()) {
    SlotUse use{Slot::kTexture, textures++,
                static_cast<uint8_t>(c.get_decoration(combined.image_id, spv::DecorationDescriptorSet)),
                static_cast<uint8_t>(c.get_decoration(combined.image_id, spv::DecorationBinding))};
    if (dummy == 0 || combined.sampler_id != dummy) {
      use.sampler_set = static_cast<uint8_t>(c.get_decoration(combined.sampler_id, spv::DecorationDescriptorSet));
      use.sampler_binding = static_cast<uint8_t>(c.get_decoration(combined.sampler_id, spv::DecorationBinding));
    }
    const auto& type = c.get_type_from_variable(combined.image_id);
    if (type.image.dim == spv::DimBuffer) {
      use.kind = Slot::kTexelBuffer;
    }
    c.set_name(combined.combined_id, "tex" + std::to_string(use.slot));
    c.set_decoration(combined.combined_id, spv::DecorationBinding, use.slot);
    out.slots.push_back(use);
  }
  for (const Resource& r : Sorted(c, resources.sampled_images)) {
    SlotUse use{Slot::kTexture, textures++, static_cast<uint8_t>(c.get_decoration(r.id, spv::DecorationDescriptorSet)),
                static_cast<uint8_t>(c.get_decoration(r.id, spv::DecorationBinding))};
    use.sampler_set = use.set;
    use.sampler_binding = use.binding;
    if (c.get_type(r.type_id).image.dim == spv::DimBuffer) {
      use.kind = Slot::kTexelBuffer;
    }
    c.unset_decoration(r.id, spv::DecorationDescriptorSet);
    c.set_decoration(r.id, spv::DecorationBinding, use.slot);
    out.slots.push_back(use);
  }
  // Texel buffers read with texelFetch have no sampler, so they aren't among the textures above
  for (const Resource& r : Sorted(c, resources.separate_images)) {
    if (c.get_type(r.type_id).image.dim != spv::DimBuffer) {
      continue;  // images without a sampler were given the dummy one, and are above
    }
    SlotUse use{Slot::kTexelBuffer, textures++, static_cast<uint8_t>(c.get_decoration(r.id, spv::DecorationDescriptorSet)),
                static_cast<uint8_t>(c.get_decoration(r.id, spv::DecorationBinding))};
    c.unset_decoration(r.id, spv::DecorationDescriptorSet);
    c.set_decoration(r.id, spv::DecorationBinding, use.slot);
    out.slots.push_back(use);
  }
  add(resources.uniform_buffers, Slot::kUniform, uniforms);
  add(resources.storage_buffers, Slot::kStorage, storage);
  add(resources.storage_images, Slot::kImage, images);
  for (const Resource& r : resources.push_constant_buffers) {
    out.push_constant_slot = uniforms++;
    out.push_constant_size = static_cast<uint32_t>(c.get_declared_struct_size(c.get_type(r.base_type_id)));
    c.set_decoration(r.id, spv::DecorationBinding, out.push_constant_slot);
  }
  if (uniforms > 16 || storage > 16 || textures > 32 || images > 8) {
    error = "too many resources: " + std::to_string(uniforms) + " uniform buffers, " + std::to_string(storage) +
            " storage buffers, " + std::to_string(textures) + " textures, " + std::to_string(images) + " images";
    return false;
  }

  out.source = SortMembers(c.compile());
  // Letting a multiplication and an addition join is twice as fast. Not in the stages that make positions: two passes
  // that draw the same object have to agree on its depth.
  if (c.get_execution_model() == spv::ExecutionModelFragment) {
    out.source = ImplicitGradients(out.source);
    constexpr std::string_view kPrecise = "precise ";
    for (size_t at = 0; (at = out.source.find(kPrecise, at)) != std::string::npos;) {
      out.source.erase(at, kPrecise.size());
    }
  }
  return true;
} catch (const std::exception& e) {
  error = e.what();
  return false;
}

}  // namespace dkvk
