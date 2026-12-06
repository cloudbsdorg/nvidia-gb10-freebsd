/* The fake nv_version_sysctl.h for seat_policy_test.sh: only the two
 * accessors the seat glue uses to reach the hw.nvidiamodeset node.
 */
#ifndef _FAKE_NV_VERSION_SYSCTL_H_
#define _FAKE_NV_VERSION_SYSCTL_H_

struct sysctl_ctx_list;
struct sysctl_oid;

struct sysctl_ctx_list *nv_version_sysctl_modeset_ctx(void);
struct sysctl_oid *nv_version_sysctl_modeset_node(void);

#endif /* _FAKE_NV_VERSION_SYSCTL_H_ */
