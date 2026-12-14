// Copyright 2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

package org.citra.citra_emu.features.updatechecker

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageInstaller
import android.util.Log
import android.widget.Toast
import androidx.core.content.IntentCompat
import org.citra.citra_emu.R

/**
 * The system installer's answers about an update (UpdateChecker): its confirmation to show (the
 * user's), or why it failed. On success this app is replaced, its process gone. It logs to
 * Android's log: a process started for this answer alone has not loaded the emulator's library.
 */
class UpdateInstallReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val status =
            intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)
        when (status) {
            PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                try {
                    val prompt = IntentCompat.getParcelableExtra(intent, Intent.EXTRA_INTENT, Intent::class.java)
                    checkNotNull(prompt) { "No confirmation intent" }
                    context.startActivity(prompt.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                } catch (e: RuntimeException) {
                    Log.w(TAG, "Could not open the installer", e)
                    Toast.makeText(context, R.string.update_installer_unavailable, Toast.LENGTH_LONG).show()
                }
            }

            PackageInstaller.STATUS_SUCCESS -> Log.i(TAG, "installed")

            PackageInstaller.STATUS_FAILURE_ABORTED -> Log.i(TAG, "install cancelled")

            else -> {
                val reason = intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE)
                    ?: "status $status"
                Log.w(TAG, "install failed: $reason")
                Toast.makeText(
                    context,
                    context.getString(R.string.update_install_failed, reason),
                    Toast.LENGTH_LONG
                ).show()
            }
        }
    }

    private companion object {
        const val TAG = "AzaharUpdate"
    }
}
