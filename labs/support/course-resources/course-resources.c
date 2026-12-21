#include "course-resources.h"
extern const unsigned char __course_inputs_start[];
struct header { char magic[8]; uint32_t count, pages, entries, refs, data, bytes; };
struct entry { char name[192]; uint32_t bytes, first, count, kind; };
static const struct header *header(void) { return (const void *)__course_inputs_start; }
static const struct entry *entries(void) { return (const void *)(__course_inputs_start + header()->entries); }
size_t oslab_course_input_count(void) { return header()->count; }
const char *oslab_course_input_name(size_t index) { return index < header()->count ? entries()[index].name : NULL; }
size_t oslab_course_input_size(size_t index) { return index < header()->count ? entries()[index].bytes : 0; }
static int equal(const char *a, const char *b) { while (*a && *a == *b) { ++a; ++b; } return *a == *b; }
int64_t oslab_course_input_copy(const char *name, void *destination, size_t capacity)
{
    if (!name || !destination) return -1;
    const struct entry *entry = NULL;
    for (uint32_t i = 0; i < header()->count; ++i)
        if (equal(name, entries()[i].name)) { entry = &entries()[i]; break; }
    if (!entry || capacity < entry->bytes) return -1;
    const uint32_t *refs = (const void *)(__course_inputs_start + header()->refs);
    unsigned char *out = destination;
    size_t copied = 0;
    for (uint32_t i = 0; i < entry->count; ++i) {
        uint32_t page = refs[entry->first + i];
        const unsigned char *source = page ? __course_inputs_start + header()->data + (size_t)(page - 1) * 4096 : NULL;
        size_t bytes = entry->bytes - copied; if (bytes > 4096) bytes = 4096;
        for (size_t n = 0; n < bytes; ++n) out[copied + n] = source ? source[n] : 0;
        copied += bytes;
    }
    return (int64_t)copied;
}
