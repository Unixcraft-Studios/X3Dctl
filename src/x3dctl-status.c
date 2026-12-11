#include "x3dctl-common.h"
#include "x3dctl-x3d.h"
#include "x3dctl-topology.h"
#include "x3dctl-irq.h"
#include "x3dctl-status.h"

static void print_cpu_model(void)
{
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f)
        return;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "model name", 10) == 0) {
            char *colon = strchr(line, ':');
            if (colon)
                printf("CPU: %s", colon + 2);
            break;
        }
    }

    fclose(f);
}

static int irqbalance_active(void)
{
    int ret = system("systemctl is-active --quiet irqbalance 2>/dev/null");
    return ret == 0;
}

static const char *topology_type_name(enum x3d_topology_type type)
{
    switch (type) {
    case X3D_TOPO_SINGLE: return "Single L3 domain";
    case X3D_TOPO_SYMMETRIC: return "Symmetric dual domain";
    case X3D_TOPO_ASYMMETRIC_X3D: return "Asymmetric X3D";
    case X3D_TOPO_DUAL_X3D: return "Dual X3D";
    case X3D_TOPO_MULTI_DOMAIN: return "Multi-domain";
    default: return "Unknown";
    }
}

static void print_topology(const struct x3d_topology *topo)
{
    printf("\nCPU Topology:\n");
    printf("  Type: %s\n", topology_type_name(topo->type));
    printf("  L3 domains: %u\n", topo->domain_count);
    for (unsigned int i = 0; i < topo->domain_count; i++) {
        char hex[CPU_SETSIZE / 4 + 32];
        topology_cpuset_to_hexmask(&topo->domains[i].mask, hex, sizeof(hex));
        printf("  Domain %u: L3=%lu KB, CPUs=%u, mask=0x%s",
               i, topo->domains[i].size_kb,
               (unsigned int)CPU_COUNT(&topo->domains[i].mask), hex);
        if (topo->ranking_valid)
            printf(", CPPC avg=%.2f, peak=%u",
                   (double)topo->domains[i].rank_sum / topo->domains[i].ranked_cpus,
                   topo->domains[i].best_perf);
        putchar('\n');
    }
    static const char *const sources[] = {
        "Unavailable/incomplete", "amd_pstate_prefcore_ranking",
        "acpi_cppc/highest_perf", "amd_pstate_highest_perf"
    };
    unsigned int source = topo->ranking_source;
    if (source >= sizeof(sources) / sizeof(sources[0]))
        source = 0;
    printf("  CPPC ranking: %s\n", sources[source]);
    if (topo->ranking_selected)
        printf("  Placement: Primary/Secondary via CPPC ranking\n");
    else if (topo->affinity_roles_valid)
        printf("  Placement: Cache/Frequency via asymmetric L3\n");
    else
        printf("  Placement: No distinct domain roles (inherited process affinity)\n");
}

int status_print_report(const char *sysfs_path, struct x3d_topology *topo)
{
    if (!topo)
        return 1;

    printf("o=========================================o\n");
    printf("          X3DCTL SYSTEM STATUS\n");
    printf("o=========================================o\n");

    print_cpu_model();

    char mode_buf[32] = {0};
    if (!sysfs_path || x3d_read_mode(sysfs_path, mode_buf, sizeof(mode_buf)) != 0)
        mode_buf[0] = '\0';

    printf("\nMode: %s\n", mode_buf[0] ? mode_buf :
           (sysfs_path ? "Unknown" : "Unavailable (No X3D driver)"));

    if (irqbalance_active())
        printf("irqbalance Service: ACTIVE (may override steering)\n");
    else
        printf("irqbalance Service: OFF\n");

    if (topology_init(topo) != 0) {
        printf("\nCPU Topology: unavailable (validation failed)\n");
        printf("\nGPU IRQ Audit: unavailable\n");
        printf("o=========================================o\n");
        return 0;
    }

    print_topology(topo);

    const char *primary = topo->ranking_selected ? "Primary" : "Cache";
    const char *secondary = topo->ranking_selected ? "Secondary" : "Frequency";
    char cache_hex[CPU_SETSIZE / 4 + 32];
    char freq_hex[CPU_SETSIZE / 4 + 32];
    char full_hex[CPU_SETSIZE / 4 + 32];

    topology_cpuset_to_hexmask(&topo->cache_mask, cache_hex, sizeof(cache_hex));
    topology_cpuset_to_hexmask(&topo->freq_mask, freq_hex, sizeof(freq_hex));

    cpu_set_t full_mask;
    topology_build_full_mask(topo, &full_mask);
    topology_cpuset_to_hexmask(&full_mask, full_hex, sizeof(full_hex));

    if (topo->affinity_roles_valid) {
        printf("  %s CCD: 0x%s\n", primary, cache_hex);
        printf("  %s CCD: 0x%s\n", secondary, freq_hex);
    }

    FILE *f = fopen("/proc/interrupts", "r");
    if (!f) {
        printf("\nGPU IRQ Audit: unavailable\n");
        printf("o=========================================o\n");
        return 0;
    }

    printf("\nGPU IRQ Audit:\n");

    char line[512];
    int all_full = 1;
    int all_freq = 1;
    int all_cache = 1;
    int irq_found = 0;

    while (fgets(line, sizeof(line), f)) {
        if (!irq_is_gpu_line(line))
            continue;

        char *colon = strchr(line, ':');
        if (!colon)
            continue;

        *colon = '\0';

        int irq = atoi(line);
        if (irq <= 0)
            continue;

        char current_mask[256];
        if (irq_read_mask(irq, current_mask, sizeof(current_mask)) != 0)
            continue;

        irq_found = 1;

        printf("  IRQ %d → 0x%s\n", irq, current_mask);

        if (strcasecmp(current_mask, full_hex) != 0)
            all_full = 0;

        if (strcasecmp(current_mask, freq_hex) != 0)
            all_freq = 0;

        if (strcasecmp(current_mask, cache_hex) != 0)
            all_cache = 0;
    }

    fclose(f);

    printf("\nIRQ Steering: ");

    if (!irq_found) {
        printf("No GPU IRQs detected\n");
    } else if (all_full) {
        printf("DISABLED (Full Mask)\n");
    } else if (topo->affinity_roles_valid && all_freq) {
        printf("Pinned to %s CCD\n", secondary);
    } else if (topo->affinity_roles_valid && all_cache) {
        printf("Pinned to %s CCD\n", primary);
    } else {
        printf("Custom / Mixed\n");
    }

    printf("o=========================================o\n");
    return 0;
}
