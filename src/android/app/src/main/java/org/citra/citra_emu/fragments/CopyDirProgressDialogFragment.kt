// Copyright 2023-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

package org.citra.citra_emu.fragments

import android.app.Dialog
import android.net.Uri
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import android.widget.Toast
import androidx.fragment.app.DialogFragment
import androidx.fragment.app.FragmentActivity
import androidx.fragment.app.activityViewModels
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.citra.citra_emu.CitraApplication
import org.citra.citra_emu.R
import org.citra.citra_emu.databinding.DialogCopyDirBinding
import org.citra.citra_emu.model.SetupCallback
import org.citra.citra_emu.NativeLibrary
import org.citra.citra_emu.utils.CiaQueue
import org.citra.citra_emu.utils.CitraDirectoryHelper
import org.citra.citra_emu.utils.ciaText
import org.citra.citra_emu.utils.FileUtil
import org.citra.citra_emu.utils.PermissionsHandler
import org.citra.citra_emu.viewmodel.HomeViewModel

class CopyDirProgressDialogFragment : DialogFragment() {
    private var _binding: DialogCopyDirBinding? = null
    private val binding get() = _binding!!

    private val homeViewModel: HomeViewModel by activityViewModels()

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        _binding = DialogCopyDirBinding.inflate(layoutInflater)

        isCancelable = false
        return MaterialAlertDialogBuilder(requireContext())
            .setView(binding.root)
            .setTitle(R.string.moving_data)
            .create()
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View = binding.root

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)

        viewLifecycleOwner.lifecycleScope.apply {
            launch {
                repeatOnLifecycle(Lifecycle.State.CREATED) {
                    homeViewModel.messageText.collectLatest { binding.messageText.text = it }
                }
            }
            launch {
                repeatOnLifecycle(Lifecycle.State.CREATED) {
                    homeViewModel.dirProgress.collectLatest {
                        binding.progressBar.max = homeViewModel.maxDirProgress.value
                        binding.progressBar.progress = it
                    }
                }
            }
            launch {
                repeatOnLifecycle(Lifecycle.State.CREATED) {
                    homeViewModel.copyComplete.collect {
                        if (it) {
                            homeViewModel.setUserDir(
                                requireActivity(),
                                PermissionsHandler.citraDirectory.path!!
                            )
                            homeViewModel.copyInProgress = false
                            homeViewModel.setPickingUserDir(false)
                            Toast.makeText(
                                requireContext(),
                                R.string.copy_complete,
                                Toast.LENGTH_SHORT
                            ).show()
                            dismiss()
                        }
                    }
                }
            }
        }
    }

    override fun onDestroy() {
        super.onDestroy()
        _binding = null
    }

    companion object {
        const val TAG = "CopyDirProgressDialog"

        fun newInstance(
            activity: FragmentActivity,
            previous: Uri,
            path: Uri,
            callback: SetupCallback? = null
        ): CopyDirProgressDialogFragment? {
            val viewModel = ViewModelProvider(activity)[HomeViewModel::class.java]
            if (viewModel.copyInProgress) {
                return null
            }
            viewModel.clearCopyInfo()
            viewModel.copyInProgress = true
            viewModel.setCopyComplete(false)

            activity.lifecycleScope.launch {
                val copied = withContext(Dispatchers.IO) {
                    CiaQueue.exclusive {
                        val destination = CiaQueue.journal(activity, path)
                        if (listOf(".stage", ".swap", ".done").any { java.io.File(destination + it).exists() } ||
                            previous != PermissionsHandler.citraDirectory ||
                            !NativeLibrary.recoverCia(CiaQueue.journal(activity))
                        ) return@exclusive false
                        var activated = false
                        FileUtil.copyDir(
                            previous.toString(),
                            path.toString(),
                            object : FileUtil.CopyDirListener {
                                override fun onSearchProgress(directoryName: String) {
                                    viewModel.onUpdateSearchProgress(
                                        CitraApplication.appContext.resources,
                                        directoryName
                                    )
                                }

                                override fun onCopyProgress(filename: String, progress: Int, max: Int) {
                                    viewModel.onUpdateCopyProgress(
                                        CitraApplication.appContext.resources,
                                        filename,
                                        progress,
                                        max
                                    )
                                }

                                override fun onComplete() {
                                    activated = CitraDirectoryHelper.initializeCitraDirectory(path)
                                }
                            }
                        )
                        activated
                    }
                }
                if (copied) {
                    callback?.onStepCompleted(0, false)
                    viewModel.setCopyComplete(true)
                } else {
                    viewModel.copyInProgress = false
                    viewModel.setPickingUserDir(false)
                    val dialog = activity.supportFragmentManager.findFragmentByTag(TAG)
                    (dialog as? DialogFragment)?.dismissAllowingStateLoss()
                    Toast.makeText(activity, activity.ciaText(
                        "迁移未完成，已保留原目录。请检查安装状态、权限和剩余空间。",
                        "Migration incomplete. Original directory kept. Check installs, access and free space."
                    ), Toast.LENGTH_LONG).show()
                }
            }
            return CopyDirProgressDialogFragment()
        }
    }
}
