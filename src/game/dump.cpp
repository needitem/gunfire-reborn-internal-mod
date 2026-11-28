#include "game.h"
#include "../core/log.h"
#include <cstdio>

// Writes every Assembly-CSharp class (fields with offsets, methods with RVAs) to gfr_metadata_dump.txt.
// Re-run after each game update: offsets and signatures drift between builds.

static void DumpClassToFile(FILE* f, Il2CppClass* klass, int depth) {
    if (!klass || !f) return;

    const char* className = il2cpp_class_get_name ? il2cpp_class_get_name(klass) : "???";
    const char* ns = il2cpp_class_get_namespace ? il2cpp_class_get_namespace(klass) : "";

    // Print class header with namespace
    if (ns && ns[0])
        fprintf(f, "%*sclass %s.%s", depth * 2, "", ns, className);
    else
        fprintf(f, "%*sclass %s", depth * 2, "", className);

    // Print parent class
    if (il2cpp_class_get_parent) {
        Il2CppClass* parent = il2cpp_class_get_parent(klass);
        if (parent && parent != klass) {
            const char* parentName = il2cpp_class_get_name ? il2cpp_class_get_name(parent) : "???";
            fprintf(f, " : %s", parentName);
        }
    }
    fprintf(f, " {\n");

    // Dump fields
    if (il2cpp_class_get_fields && il2cpp_field_get_name) {
        void* fiter = nullptr;
        void* field;
        while ((field = il2cpp_class_get_fields(klass, &fiter)) != nullptr) {
            const char* fname = il2cpp_field_get_name(field);
            if (!fname) continue;
            const char* ftypeName = "?";
            if (il2cpp_field_get_type && il2cpp_type_get_name) {
                void* ftype = il2cpp_field_get_type(field);
                if (ftype) {
                    const char* tn = il2cpp_type_get_name(ftype);
                    if (tn) ftypeName = tn;
                }
            }
            size_t offset = il2cpp_field_get_offset ? il2cpp_field_get_offset(field) : 0;
            fprintf(f, "%*s  [0x%zx] %s %s;\n", depth * 2, "", offset, ftypeName, fname);
        }
    }

    // Dump methods
    if (il2cpp_class_get_methods && il2cpp_method_get_name) {
        void* miter = nullptr;
        void* method;
        while ((method = il2cpp_class_get_methods(klass, &miter)) != nullptr) {
            const char* mname = il2cpp_method_get_name(method);
            if (!mname) continue;

            // Return type
            const char* retTypeName = "void";
            if (il2cpp_method_get_return_type && il2cpp_type_get_name) {
                void* retType = il2cpp_method_get_return_type(method);
                if (retType) {
                    const char* rtn = il2cpp_type_get_name(retType);
                    if (rtn) retTypeName = rtn;
                }
            }

            int paramCount = il2cpp_method_get_param_count ? il2cpp_method_get_param_count(method) : 0;

            // Method pointer
            void* ptr = nullptr;
            if (il2cpp_method_get_pointer) ptr = il2cpp_method_get_pointer((Il2CppMethod*)method);
            if (!ptr) ptr = *(void**)method;

            fprintf(f, "%*s  %s %s(", depth * 2, "", retTypeName, mname);

            // Parameter types
            if (il2cpp_method_get_param && il2cpp_type_get_name && paramCount > 0) {
                for (int p = 0; p < paramCount; p++) {
                    void* paramType = il2cpp_method_get_param(method, p);
                    const char* ptn = "?";
                    if (paramType) {
                        const char* tn = il2cpp_type_get_name(paramType);
                        if (tn) ptn = tn;
                    }
                    if (p > 0) fprintf(f, ", ");
                    fprintf(f, "%s", ptn);
                }
            } else if (paramCount > 0) {
                fprintf(f, "%d params", paramCount);
            }

            fprintf(f, ") // RVA: 0x%llx\n", ptr ? (unsigned long long)((uintptr_t)ptr - (uintptr_t)g_GameAssembly) : 0ULL);
        }
    }

    fprintf(f, "%*s}\n\n", depth * 2, "");
}

void DumpAllMetadata() {
    if (!il2cpp_image_get_class_count || !il2cpp_image_get_class) {
        ModLog("[GFR Mod] Metadata dump: missing il2cpp_image_get_class_count/get_class APIs\n");
        return;
    }

    auto imgCSharp = g_ImgCSharp;

    // Write dump to game directory
    const char* dumpPath = "gfr_metadata_dump.txt";
    FILE* f = fopen(dumpPath, "w");
    if (!f) {
        // Try desktop
        dumpPath = "C:\\Users\\th072\\Desktop\\gfr_metadata_dump.txt";
        f = fopen(dumpPath, "w");
    }
    if (!f) {
        ModLog("[GFR Mod] Metadata dump: failed to open output file\n");
        return;
    }

    size_t classCount = il2cpp_image_get_class_count(imgCSharp);
    ModLog("[GFR Mod] Metadata dump: %zu classes in Assembly-CSharp\n", classCount);
    fprintf(f, "// GFR Metadata Dump - Assembly-CSharp\n");
    fprintf(f, "// Total classes: %zu\n\n", classCount);

    for (size_t i = 0; i < classCount; i++) {
        __try {
            Il2CppClass* klass = il2cpp_image_get_class(imgCSharp, i);
            if (!klass) continue;
            DumpClassToFile(f, klass, 0);
        } __except(EXCEPTION_EXECUTE_HANDLER) {
            fprintf(f, "// [ERROR] Exception dumping class index %zu\n\n", i);
        }
    }

    fclose(f);
    ModLog("[GFR Mod] Metadata dump complete: %s (%zu classes)\n", dumpPath, classCount);
}
