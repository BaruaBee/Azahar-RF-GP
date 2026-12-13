// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

package org.citra.citra_emu.utils

import android.content.Intent
import android.net.Uri
import androidx.fragment.app.FragmentActivity
import androidx.lifecycle.ViewModelProvider
import org.citra.citra_emu.fragments.CitraDirectoryDialogFragment
import org.citra.citra_emu.fragments.CopyDirProgressDialogFragment
import org.citra.citra_emu.model.SetupCallback
import org.citra.citra_emu.viewmodel.HomeViewModel

/**
 * Citra directory initialization ui flow controller.
 */
class CitraDirectoryHelper(
    private val fragmentActivity: FragmentActivity,
    private val lostPermission: Boolean
) {
    fun showCitraDirectoryDialog(
        result: Uri,
        callback: SetupCallback? = null,
        buttonState: () -> Unit
    ) {
        if (CiaQueue.directoryLock.readLockCount > 0) {
            android.widget.Toast.makeText(fragmentActivity, fragmentActivity.ciaText(
                "请先退出游戏并等待安装结束后再更换用户目录", "Close games and wait for installation before changing directories."
            ), android.widget.Toast.LENGTH_LONG).show()
            buttonState()
            return
        }
        val citraDirectoryDialog = CitraDirectoryDialogFragment.newInstance(
            fragmentActivity,
            result.toString(),
            CitraDirectoryDialogFragment.Listener { moveData: Boolean, path: Uri ->
                val previous = PermissionsHandler.citraDirectory
                // Do noting if user select the previous path.
                if (path == previous && !lostPermission) {
                    return@Listener
                }

                val takeFlags = Intent.FLAG_GRANT_WRITE_URI_PERMISSION or
                    Intent.FLAG_GRANT_READ_URI_PERMISSION
                fragmentActivity.contentResolver.takePersistableUriPermission(
                    path,
                    takeFlags
                )
                if (!moveData || previous.toString().isEmpty()) {
                    val changed = initializeCitraDirectory(path)
                    buttonState()
                    if (!changed) {
                        android.widget.Toast.makeText(fragmentActivity, fragmentActivity.ciaText(
                            "未切换目录，请检查权限并等待安装结束。",
                            "Directory not changed. Check access and wait for installation."
                        ), android.widget.Toast.LENGTH_LONG).show()
                        return@Listener
                    }
                    val viewModel = ViewModelProvider(fragmentActivity)[HomeViewModel::class.java]
                    viewModel.setUserDir(fragmentActivity, path.path!!)
                    viewModel.setPickingUserDir(false)
                    return@Listener
                }

                // If user check move data, show copy progress dialog.
                CopyDirProgressDialogFragment.newInstance(
                    fragmentActivity,
                    previous,
                    path,
                    callback
                )
                    ?.show(
                        fragmentActivity.supportFragmentManager,
                        CopyDirProgressDialogFragment.TAG
                    )
            }
        )
        citraDirectoryDialog.show(
            fragmentActivity.supportFragmentManager,
            CitraDirectoryDialogFragment.TAG
        )
    }

    companion object {
        fun initializeCitraDirectory(path: Uri): Boolean = CiaQueue.exclusive {
            val previous = PermissionsHandler.citraDirectory
            PermissionsHandler.setCitraDirectory(path.toString())
            DirectoryInitialization.resetCitraDirectoryState()
            DirectoryInitialization.start()
            if (DirectoryInitialization.areCitraDirectoriesReady()) {
                true
            } else {
                PermissionsHandler.setCitraDirectory(previous.toString())
                DirectoryInitialization.resetCitraDirectoryState()
                DirectoryInitialization.start()
                false
            }
        }
    }
}
