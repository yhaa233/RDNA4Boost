package com.rdna4boost.shader;

import com.rdna4boost.config.Rdna4Config;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.Map;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Unified AMD RDNA 4 GLSL Shader Optimizer for Iris (1.7.x - 1.12.x, OpenGL & Vulkan).
 * Includes:
 *  1. Pass-through Terrain Geometry Shader elimination (restores AMD RDNA 4 NGG fast-path on OpenGL).
 *  2. ITT 3.2 GI_SpatialFilter const vec2 offset[49] scratch-spill array elimination on AMD OpenGL.
 *  3. RSM / GI sample macro capping to prevent VGPR spilling & CU occupancy collapse.
 *  4. Dynamic FSR 4 mipmap gradient scaling (rdna4FsrGradScale) for explicit textureGrad / dFdx/dFdy shaders.
 *  5. Optional GL_AMD_gpu_shader_half_float hint.
 */
public final class AmdRdna4ShaderOptimizer {
    private static final Logger LOGGER = LoggerFactory.getLogger("RDNA4Boost");
    private static final AtomicInteger INSPECTED_COUNT = new AtomicInteger();
    private static final AtomicInteger OPTIMIZED_COUNT = new AtomicInteger();

    private static final Pattern RSM_SAMPLE_MACRO = Pattern.compile(
        "(?m)^(\\s*#\\s*define\\s+(?:RSM_SAMPLES|RSM_SAMPLE_COUNT|GI_SAMPLES|RSM_STEPS|INDIRECT_SAMPLES|VOXEL_GI_SAMPLES)\\s+)(\\d+)\\b"
    );

    private static final Pattern ITT_GI_OFFSET_ARRAY = Pattern.compile(
        "const\\s+vec2\\s+offset\\s*\\[\\s*49\\s*\\]\\s*=\\s*vec2\\s*\\[\\s*49\\s*\\]\\s*\\([\\s\\S]*?\\)\\s*;"
    );
    private static final Pattern ITT_GI_OFFSET_LOOP = Pattern.compile(
        "for\\s*\\(\\s*int\\s+i\\s*=\\s*0\\s*;\\s*i\\s*<\\s*49\\s*;\\s*i\\s*\\+\\+\\s*\\)\\s*\\{"
    );

    private static final Pattern VERSION_DIRECTIVE = Pattern.compile("(?m)^(\\s*#\\s*version\\s+\\d+(?:\\s+\\w+)?\\s*)$");

    private static final Pattern ITT_ANISO_DFDX = Pattern.compile("dFdx\\s*\\(\\s*tilesCoord\\s*\\)");
    private static final Pattern ITT_ANISO_DFDY = Pattern.compile("dFdy\\s*\\(\\s*tilesCoord\\s*\\)");
    private static final Pattern ITT_TEXTURE_GRAD = Pattern.compile(
        "textureGrad\\s*\\(\\s*([A-Za-z_]\\w*)\\s*,\\s*([^,();]+)\\s*,\\s*duv1\\s*,\\s*duv2\\s*\\)"
    );

    private static final Pattern IN_COLOR     = Pattern.compile("(?m)^(\\s*)in\\s+vec3\\s+color\\s*;");
    private static final Pattern IN_TEXCOORD  = Pattern.compile("(?m)^(\\s*)in\\s+vec2\\s+texCoord\\s*;");
    private static final Pattern IN_VIEWPOS   = Pattern.compile("(?m)^(\\s*)in\\s+vec3\\s+viewPos\\s*;");
    private static final Pattern IN_TBN       = Pattern.compile("(?m)^(\\s*)in\\s+mat3\\s+tbn\\s*;");
    private static final Pattern IN_BLOCKLGT  = Pattern.compile("(?m)^(\\s*)in\\s+vec2\\s+blockLight\\s*;");
    private static final Pattern IN_MATIDS    = Pattern.compile("(?m)^(\\s*)flat\\s+in\\s+float\\s+materialIDs\\s*;");
    private static final Pattern IN_TEXRES    = Pattern.compile("(?m)^(\\s*)flat\\s+in\\s+float\\s+textureResolution\\s*;");
    private static final Pattern VOID_MAIN    = Pattern.compile("void\\s+main\\s*\\(\\s*\\)\\s*\\{");

    public static void resetCounters() {
        INSPECTED_COUNT.set(0);
        OPTIMIZED_COUNT.set(0);
    }

    public static int getInspectedCount() { return INSPECTED_COUNT.get(); }
    public static int getOptimizedCount() { return OPTIMIZED_COUNT.get(); }

    public static String[] tryEliminateTerrainGeometryShader(String programName, String vertex, String geometry, String fragment) {
        Rdna4Config cfg = Rdna4Config.get();
        if (!cfg.amdShaderOptEnabled || !cfg.eliminateTerrainGsEnabled) return null;
        if (vertex == null || geometry == null || fragment == null) return null;

        if (!geometry.contains("textureResolution") || !geometry.contains("v_texCoord") ||
            !geometry.contains("EmitVertex") || !geometry.contains("max_vertices = 3")) {
            return null;
        }
        if (!vertex.contains("v_color") || !vertex.contains("v_texCoord") ||
            !vertex.contains("v_viewPos") || !vertex.contains("v_blockLight") || !vertex.contains("v_materialIDs")) {
            return null;
        }
        if (fragment.contains("v_color") || !fragment.contains("textureResolution")) {
            return null;
        }

        Matcher mColor = IN_COLOR.matcher(fragment);
        Matcher mTex   = IN_TEXCOORD.matcher(fragment);
        Matcher mView  = IN_VIEWPOS.matcher(fragment);
        Matcher mLight = IN_BLOCKLGT.matcher(fragment);
        Matcher mMat   = IN_MATIDS.matcher(fragment);
        Matcher mRes   = IN_TEXRES.matcher(fragment);
        Matcher mMain  = VOID_MAIN.matcher(fragment);
        if (!mColor.find() || !mTex.find() || !mView.find() || !mLight.find() ||
            !mMat.find() || !mRes.find() || !mMain.find()) {
            return null;
        }

        boolean hasVsTbn = IN_TBN.matcher(fragment).find() && vertex.contains("v_tbn");
        boolean hasAtlasSize = fragment.contains("atlasSize");

        String out = fragment;
        out = IN_COLOR.matcher(out).replaceFirst("$1in vec3 v_color;\n$1vec3 color;");
        out = IN_TEXCOORD.matcher(out).replaceFirst("$1in vec2 v_texCoord;\n$1vec2 texCoord;");
        out = IN_VIEWPOS.matcher(out).replaceFirst("$1in vec3 v_viewPos;\n$1vec3 viewPos;");
        out = IN_BLOCKLGT.matcher(out).replaceFirst("$1in vec2 v_blockLight;\n$1vec2 blockLight;");
        out = IN_MATIDS.matcher(out).replaceFirst("$1flat in float v_materialIDs;\n$1float materialIDs;");
        if (hasVsTbn) {
            out = IN_TBN.matcher(out).replaceFirst("$1in mat3 v_tbn;\n$1mat3 tbn;");
        }
        out = IN_TEXRES.matcher(out).replaceFirst("$1float textureResolution;");

        StringBuilder initBlock = new StringBuilder();
        initBlock.append("void main(){\n");
        initBlock.append("    color = v_color;\n");
        initBlock.append("    texCoord = v_texCoord;\n");
        initBlock.append("    viewPos = v_viewPos;\n");
        initBlock.append("    blockLight = v_blockLight;\n");
        initBlock.append("    materialIDs = v_materialIDs;\n");
        if (hasVsTbn) initBlock.append("    tbn = v_tbn;\n");
        if (hasAtlasSize) {
            initBlock.append("    {\n");
            initBlock.append("        vec2 _r4_cs = max(\n");
            initBlock.append("            abs(dFdx(texCoord)) / max(length(dFdx(viewPos)), 1e-6),\n");
            initBlock.append("            abs(dFdy(texCoord)) / max(length(dFdy(viewPos)), 1e-6)\n");
            initBlock.append("        );\n");
            initBlock.append("        float _r4_tr = max(floor(max(float(atlasSize.x) * _r4_cs.x, float(atlasSize.y) * _r4_cs.y) + 0.5), 1.0);\n");
            initBlock.append("        textureResolution = exp2(round(log2(_r4_tr)));\n");
            initBlock.append("    }\n");
        } else {
            initBlock.append("    textureResolution = 16.0;\n");
        }

        out = VOID_MAIN.matcher(out).replaceFirst(Matcher.quoteReplacement(initBlock.toString()));
        INSPECTED_COUNT.incrementAndGet();
        OPTIMIZED_COUNT.incrementAndGet();
        LOGGER.info("[RDNA4Boost] Eliminated pass-through gbuffers_terrain.gsh in '{}' -> pure VS+FS NGG fast-path!", programName);
        return new String[]{ null, out };
    }

    public static <K> void optimizeShaderMap(String programName, Map<K, String> shaderSources, boolean isOpenGL) {
        Rdna4Config cfg = Rdna4Config.get();
        if (!cfg.amdShaderOptEnabled || shaderSources == null || shaderSources.isEmpty()) return;

        for (Map.Entry<K, String> entry : shaderSources.entrySet()) {
            String src = entry.getValue();
            if (src == null || src.isEmpty()) continue;
            INSPECTED_COUNT.incrementAndGet();
            String optimized = optimizeSingleSourceInternal(programName + ":" + entry.getKey(), src, isOpenGL, cfg);
            if (!optimized.equals(src)) {
                entry.setValue(optimized);
                OPTIMIZED_COUNT.incrementAndGet();
            }
        }
    }

    public static String optimizeSingleSource(String stageName, String source, boolean isOpenGL) {
        Rdna4Config cfg = Rdna4Config.get();
        if (!cfg.amdShaderOptEnabled || source == null || source.isEmpty()) return source;
        INSPECTED_COUNT.incrementAndGet();
        String result = optimizeSingleSourceInternal(stageName, source, isOpenGL, cfg);
        if (!result.equals(source)) {
            OPTIMIZED_COUNT.incrementAndGet();
        }
        return result;
    }

    private static String optimizeSingleSourceInternal(String stageName, String src, boolean isOpenGL, Rdna4Config cfg) {
        String out = src;
        boolean changed = false;

        if (cfg.rsmLoopAccelEnabled) {
            int cap = cfg.rsmMaxSamplesCap;
            Matcher m = RSM_SAMPLE_MACRO.matcher(out);
            StringBuilder sb = new StringBuilder();
            boolean rsmPatched = false;
            while (m.find()) {
                int original = Integer.parseInt(m.group(2));
                if (original > cap) {
                    m.appendReplacement(sb, Matcher.quoteReplacement(m.group(1) + cap + " /* RDNA4Boost capped from " + original + " */"));
                    rsmPatched = true;
                } else {
                    m.appendReplacement(sb, Matcher.quoteReplacement(m.group(0)));
                }
            }
            if (rsmPatched) {
                m.appendTail(sb);
                out = sb.toString();
                changed = true;
                LOGGER.info("[RDNA4Boost] Capped heavy RSM/GI sample macro in {}", stageName);
            }
        }

        if (isOpenGL && out.contains("offset[49]") && out.contains("offset[i]")) {
            Matcher am = ITT_GI_OFFSET_ARRAY.matcher(out);
            Matcher lm = ITT_GI_OFFSET_LOOP.matcher(out);
            if (am.find() && lm.find()) {
                String step = am.replaceFirst("/* RDNA4Boost: eliminated const vec2 offset[49] scratch spill */");
                step = ITT_GI_OFFSET_LOOP.matcher(step).replaceFirst(
                    "for (int i = 0; i < 49; i++) {\n\t\tvec2 _r4_giOff = vec2(float(i % 7 - 3), float(i / 7 - 3));"
                );
                step = step.replace("offset[i]", "_r4_giOff");
                out = step;
                changed = true;
                LOGGER.info("[RDNA4Boost] Eliminated AMD OpenGL scratch-spill array const vec2 offset[49] in {}", stageName);
            }
        }

        if (cfg.amdFp16HintEnabled && isOpenGL && !out.contains("GL_AMD_gpu_shader_half_float")) {
            Matcher vm = VERSION_DIRECTIVE.matcher(out);
            if (vm.find()) {
                String replacement = vm.group(1) + "\n#extension GL_AMD_gpu_shader_half_float : enable\n";
                out = vm.replaceFirst(Matcher.quoteReplacement(replacement));
                changed = true;
            }
        }

        return changed ? out : src;
    }

    public static <K> void optimizeGbufferMipLod(String programName, Map<K, String> shaderSources) {
        if (shaderSources == null || shaderSources.isEmpty()) return;

        for (Map.Entry<K, String> entry : shaderSources.entrySet()) {
            if (entry.getKey() == null || !"FRAGMENT".equals(entry.getKey().toString())) continue;
            String src = entry.getValue();
            if (src == null || src.isEmpty() || src.contains("rdna4FsrGradScale")) continue;

            boolean matched = false;
            String out = src;

            if (out.contains("tilesCoord")) {
                String step1 = ITT_ANISO_DFDX.matcher(out).replaceAll("(dFdx(tilesCoord) * rdna4FsrGradScale)");
                String step2 = ITT_ANISO_DFDY.matcher(step1).replaceAll("(dFdy(tilesCoord) * rdna4FsrGradScale)");
                if (!step2.equals(out)) {
                    out = step2;
                    matched = true;
                }
            }

            if (out.contains("textureGrad") && out.contains("duv1") && out.contains("duv2")) {
                String step3 = ITT_TEXTURE_GRAD.matcher(out).replaceAll(
                    "textureGrad($1, $2, (duv1 * rdna4FsrGradScale), (duv2 * rdna4FsrGradScale))"
                );
                if (!step3.equals(out)) {
                    out = step3;
                    matched = true;
                }
            }

            if (matched) {
                String withUniform = injectTopLevelUniform(out, "uniform float rdna4FsrGradScale;");
                if (withUniform != null) {
                    entry.setValue(withUniform);
                    OPTIMIZED_COUNT.incrementAndGet();
                    LOGGER.info("[RDNA4Boost] Injected dynamic FSR 4 mipmap gradient scaling into {}:FRAGMENT", programName);
                }
            }
        }
    }

    private static String injectTopLevelUniform(String src, String uniformDecl) {
        String[] lines = src.split("\n", -1);
        int insertAfter = -1;
        for (int i = 0; i < lines.length; i++) {
            String trimmed = lines[i].trim();
            if (trimmed.startsWith("#version") || trimmed.startsWith("#extension")) {
                insertAfter = i;
            } else if (!trimmed.isEmpty() && !trimmed.startsWith("//") && insertAfter >= 0) {
                break;
            }
        }
        if (insertAfter < 0) return null;

        StringBuilder sb = new StringBuilder(src.length() + uniformDecl.length() + 4);
        for (int i = 0; i < lines.length; i++) {
            sb.append(lines[i]);
            if (i < lines.length - 1) sb.append('\n');
            if (i == insertAfter) sb.append(uniformDecl).append('\n');
        }
        return sb.toString();
    }
}
