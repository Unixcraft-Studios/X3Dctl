#ifndef X3DCTL_TOPOLOGY_H
#define X3DCTL_TOPOLOGY_H

#include "x3dctl-common.h"

#define X3D_MAX_L3_DOMAINS 4

enum x3d_topology_type {
    X3D_TOPO_UNKNOWN = 0,
    X3D_TOPO_SINGLE,
    X3D_TOPO_SYMMETRIC,
    X3D_TOPO_ASYMMETRIC_X3D,
    X3D_TOPO_DUAL_X3D,
    X3D_TOPO_MULTI_DOMAIN
};

struct x3d_l3_domain {
    cpu_set_t mask;
    unsigned long size_kb;
    unsigned int best_perf; /* highest CPPC performance in domain */
    uint64_t rank_sum;
    unsigned int ranked_cpus; /* number of CPUs reporting the same metric */
};

struct x3d_topology {
    cpu_set_t cache_mask;
    cpu_set_t freq_mask;
    int initialized;

    cpu_set_t online_mask;
    struct x3d_l3_domain domains[X3D_MAX_L3_DOMAINS];
    unsigned int domain_count;
    enum x3d_topology_type type;
    int affinity_roles_valid;
    int ranking_valid; /* comparable CPPC rankings across all domains */
    unsigned int ranking_source; /* 0 none, 1 preferred, 2 CPPC, 3 highest */
    int ranking_selected; /* ranking resolved a symmetric domain pair */
};

/* Validate online L3 domains and initialize compatibility masks.
 * Returns 0 on success, non-zero on failure; no partial result published.
 * Domain indices are ordered by lowest online CPU, not physical CCD ID.
 * For equal-size 2-domain layouts, the higher mean CPPC rank (peak breaks ties) identifies
 * the primary foreground domain; the other is secondary.
 * If ranking is missing or ambiguous, both masks cover all online CPUs.
 * Ranking is an affinity preference, not proven lower latency.
 */
int topology_init(struct x3d_topology *topo);

/* Build the full validated online CPU mask. */
void topology_build_full_mask(const struct x3d_topology *topo, cpu_set_t *out);

/* Convert a CPU set to Linux IRQ affinity hexadecimal format. */
void topology_cpuset_to_hexmask(const cpu_set_t *set, char *out, size_t out_size);

#endif
