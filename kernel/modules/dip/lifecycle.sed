# SPDX-License-Identifier: GPL-2.0
/^static void mdp_remove(/,/^}/ {
 /v4l2_device_unregister(&mdp->v4l2_dev);/a\
	if (mdp->m2m_vdev)\
		mdp_m2m_device_unregister(mdp);
}
/^void mdp_video_device_release(/,/^}/ {
 /pm_runtime_disable(&mdp->pdev->dev);/d
 /mdp_vpu_shared_mem_free(&mdp->vpu);/d
 /scp_put(mdp->scp);/i\
	if (mdp->vpu.scp)\
		mdp_vpu_shared_mem_free(\&mdp->vpu);
 /m = mdp->mm_subsys\[idx\].mdp_mutex\[m_id\];/a\
		mdp->mm_subsys[idx].mdp_mutex[m_id] = NULL;
 /kfree(mdp);/i\
	video_device_release(vdev);
}
