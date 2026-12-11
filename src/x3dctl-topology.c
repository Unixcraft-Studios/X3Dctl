#include "x3dctl-common.h"
#include "x3dctl-topology.h"

static int read_text(const char *path, char *buf, size_t size)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 1;

    int failed = !fgets(buf, size, f);
    if (!failed && !strchr(buf, '\n') && fgetc(f) != EOF)
        failed = 1;
    if (ferror(f))
        failed = 1;
    fclose(f);
    if (failed)
        return 1;

    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

static int parse_cpu_id(const char **text, unsigned long *id)
{
    char *end;
    if (!isdigit((unsigned char)**text))
        return 1;
    errno = 0;
    *id = strtoul(*text, &end, 10);
    if (errno || *id >= CPU_SETSIZE)
        return 1;
    *text = end;
    return 0;
}

static int parse_cpu_list(const char *text, cpu_set_t *mask)
{
    CPU_ZERO(mask);
    for (;;) {
        unsigned long first, last;
        if (parse_cpu_id(&text, &first))
            return 1;
        last = first;
        if (*text == '-') {
            text++;
            if (parse_cpu_id(&text, &last) || last < first)
                return 1;
        }
        for (unsigned long cpu = first; cpu <= last; cpu++) {
            if (CPU_ISSET(cpu, mask))
                return 1;
            CPU_SET(cpu, mask);
        }
        if (*text == '\0')
            return 0;
        if (*text++ != ',')
            return 1;
    }
}

static int read_online(cpu_set_t *mask)
{
    char buf[CPU_SETSIZE * 6 + 2];
    return read_text(CPU_BASE "/online", buf, sizeof(buf)) ||
           parse_cpu_list(buf, mask);
}

static int read_l3(int cpu, const cpu_set_t *online,
                   struct x3d_l3_domain *domain)
{
    char base[PATH_MAX], path[PATH_MAX];
    char buf[CPU_SETSIZE * 6 + 2];
    snprintf(base, sizeof(base), "%s/cpu%d/cache", CPU_BASE, cpu);
    DIR *dir = opendir(base);
    if (!dir)
        return 1;

    int found = 0, failed = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        unsigned int index;
        char extra;
        if (sscanf(entry->d_name, "index%u%c", &index, &extra) != 1)
            continue;
#define READ_ATTR(attr) \
        (snprintf(path, sizeof(path), "%s/cpu%d/cache/index%u/" attr, \
                  CPU_BASE, cpu, index), read_text(path, buf, sizeof(buf)))
        if (READ_ATTR("level")) { failed = 1; break; }
        if (strcmp(buf, "3") != 0)
            continue;
        if (READ_ATTR("type") || strcmp(buf, "Unified") != 0 || found ||
            READ_ATTR("size")) { failed = 1; break; }
        char *end;
        errno = 0;
        if (!isdigit((unsigned char)buf[0])) { failed = 1; break; }
        unsigned long size = strtoul(buf, &end, 10);
        if (errno || !size || strcmp(end, "K") != 0) {
            failed = 1; break;
        }
        if (READ_ATTR("shared_cpu_list") || parse_cpu_list(buf, &domain->mask)) {
            failed = 1; break;
        }
        CPU_AND(&domain->mask, &domain->mask, online);
        if (!CPU_ISSET(cpu, &domain->mask)) { failed = 1; break; }
        domain->size_kb = size;
        found = 1;
#undef READ_ATTR
    }
    closedir(dir);
    return failed || !found;
}

/* Read a firmware performance capability, not a live clock measurement. */
static const char *const rank_attrs[] = {
    "cpufreq/amd_pstate_prefcore_ranking",
    "acpi_cppc/highest_perf",
    "cpufreq/amd_pstate_highest_perf"
};

static int read_perf_rank(int cpu, size_t source, unsigned int *rank)
{
    char path[PATH_MAX], buf[64], *end;
    if (snprintf(path, sizeof(path), "%s/cpu%d/%s",
                 CPU_BASE, cpu, rank_attrs[source]) >= (int)sizeof(path))
        return 1;
    if (read_text(path, buf, sizeof(buf)))
        return 1;
    if (!isdigit((unsigned char)buf[0]))
        return 1;
    errno = 0;
    unsigned long value = strtoul(buf, &end, 10);
    if (errno || *end || value == 0 || value > UINT32_MAX)
        return 1;
    *rank = (unsigned int)value;
    return 0;
}

/* Ranking is optional. Missing or inconsistent information cannot pick a role. */
static void collect_ranks(struct x3d_topology *topo)
{
    for (size_t source = 0;
         source < sizeof(rank_attrs) / sizeof(rank_attrs[0]); source++) {
        unsigned int total = 0;
        int failed = 0;
        for (unsigned int i = 0; i < topo->domain_count; i++) {
            topo->domains[i].best_perf = 0;
            topo->domains[i].rank_sum = 0;
            topo->domains[i].ranked_cpus = 0;
        }
        for (unsigned int i = 0; i < topo->domain_count && !failed; i++) {
            struct x3d_l3_domain *domain = &topo->domains[i];
            for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
                if (!CPU_ISSET(cpu, &domain->mask))
                    continue;
                unsigned int rank;
                if (read_perf_rank(cpu, source, &rank)) {
                    failed = 1;
                    break;
                }
                if (!domain->ranked_cpus || rank > domain->best_perf)
                    domain->best_perf = rank;
                domain->rank_sum += rank;
                domain->ranked_cpus++;
                total++;
            }
        }
        if (!failed && total == (unsigned int)CPU_COUNT(&topo->online_mask)) {
            topo->ranking_valid = 1;
            topo->ranking_source = (unsigned int)source + 1;
            return;
        }
    }
    for (unsigned int i = 0; i < topo->domain_count; i++) {
        topo->domains[i].best_perf = 0;
        topo->domains[i].rank_sum = 0;
            topo->domains[i].ranked_cpus = 0;
    }
}

static void classify(struct x3d_topology *topo)
{
    /* Compatibility fallback: never invent distinct roles. */
    topo->cache_mask = topo->online_mask;
    topo->freq_mask = topo->online_mask;
    if (topo->domain_count == 1) {
        topo->type = X3D_TOPO_SINGLE;
    } else if (topo->domain_count == 2) {
        unsigned long a = topo->domains[0].size_kb;
        unsigned long b = topo->domains[1].size_kb;
        if (a == b) {
            topo->type = a == 98304 ? X3D_TOPO_DUAL_X3D : X3D_TOPO_SYMMETRIC;
            const struct x3d_l3_domain *d0 = &topo->domains[0];
            const struct x3d_l3_domain *d1 = &topo->domains[1];
            uint64_t mean0 = d0->rank_sum * d1->ranked_cpus;
            uint64_t mean1 = d1->rank_sum * d0->ranked_cpus;
            if (topo->ranking_valid &&
                (mean0 != mean1 || d0->best_perf != d1->best_perf)) {
                unsigned int primary = mean0 != mean1 ? (mean0 > mean1 ? 0 : 1) :
                    (d0->best_perf > d1->best_perf ? 0 : 1);
                topo->cache_mask = topo->domains[primary].mask;
                topo->freq_mask = topo->domains[1 - primary].mask;
                topo->affinity_roles_valid = 1;
                topo->ranking_selected = 1;
            }
        } else if ((a == 98304 && b == 32768) ||
                   (b == 98304 && a == 32768)) {
            unsigned int cache = a > b ? 0 : 1;
            topo->type = X3D_TOPO_ASYMMETRIC_X3D;
            topo->cache_mask = topo->domains[cache].mask;
            topo->freq_mask = topo->domains[1 - cache].mask;
            topo->affinity_roles_valid = 1;
        }
    } else {
        topo->type = X3D_TOPO_MULTI_DOMAIN;
    }
}

int topology_init(struct x3d_topology *topo)
{
    if (!topo)
        return 1;
    if (topo->initialized)
        return 0;

    struct x3d_topology next = {0};
    cpu_set_t covered, current;
    CPU_ZERO(&covered);
    if (read_online(&next.online_mask))
        return 1;

    for (int cpu = 0; cpu < CPU_SETSIZE; cpu++) {
        if (!CPU_ISSET(cpu, &next.online_mask))
            continue;
        struct x3d_l3_domain domain = {0};
        if (read_l3(cpu, &next.online_mask, &domain))
            return 1;

        unsigned int i;
        for (i = 0; i < next.domain_count; i++) {
            if (CPU_EQUAL(&domain.mask, &next.domains[i].mask)) {
                if (domain.size_kb != next.domains[i].size_kb)
                    return 1;
                break;
            }
        }
        if (i < next.domain_count)
            continue;
        cpu_set_t overlap;
        CPU_AND(&overlap, &covered, &domain.mask);
        if (CPU_COUNT(&overlap) || next.domain_count == X3D_MAX_L3_DOMAINS)
            return 1;
        next.domains[next.domain_count++] = domain;
        CPU_OR(&covered, &covered, &domain.mask);
    }
    if (!next.domain_count || !CPU_EQUAL(&covered, &next.online_mask) ||
        read_online(&current) || !CPU_EQUAL(&current, &next.online_mask))
        return 1;

    collect_ranks(&next);
    classify(&next);
    next.initialized = 1;
    *topo = next;
    return 0;
}

void topology_build_full_mask(const struct x3d_topology *topo, cpu_set_t *out)
{
    if (!out)
        return;
    if (!topo || !topo->initialized) {
        CPU_ZERO(out);
        return;
    }
    *out = topo->online_mask;
}

void topology_cpuset_to_hexmask(const cpu_set_t *set, char *out, size_t out_size)
{
    if (!set || !out || out_size == 0)
        return;

    const int bits_per_chunk = 32;
    const int total_bits = CPU_SETSIZE;
    const int chunks = (total_bits + bits_per_chunk - 1) / bits_per_chunk;

    uint32_t words[chunks];
    memset(words, 0, sizeof(words));

    for (int cpu = 0; cpu < total_bits; cpu++) {
        if (CPU_ISSET(cpu, set)) {
            int word = cpu / bits_per_chunk;
            int bit  = cpu % bits_per_chunk;
            words[word] |= (1U << bit);
        }
    }

    int highest = chunks - 1;
    while (highest > 0 && words[highest] == 0)
        highest--;

    char *ptr = out;
    size_t remaining = out_size;

    for (int i = highest; i >= 0; i--) {
        int written = snprintf(ptr, remaining,
                               (i == highest) ? "%x" : ",%08x",
                               words[i]);

        if (written < 0 || (size_t)written >= remaining) {
            if (remaining > 0)
                out[out_size - 1] = '\0';
            return;
        }

        ptr += written;
        remaining -= written;
    }

    *ptr = '\0';
}
