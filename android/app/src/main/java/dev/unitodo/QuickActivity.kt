package dev.unitodo

import android.app.Activity
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.view.Gravity
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.widget.EditText

class QuickActivity : Activity() {
    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        if (Build.VERSION.SDK_INT >= 34) {
            overrideActivityTransition(OVERRIDE_TRANSITION_OPEN, 0, 0)
            overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, 0, 0)
        }
        setContentView(R.layout.quick)
        val screenHeight = resources.configuration.screenHeightDp
        window.setGravity(Gravity.TOP or Gravity.CENTER_HORIZONTAL)
        window.attributes = window.attributes.apply {
            y = (minOf(96, screenHeight / 9) * resources.displayMetrics.density).toInt()
        }
        if (screenHeight < 480) {
            window.setSoftInputMode(
                WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE or
                    WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE
            )
        }
        val title = findViewById<EditText>(R.id.title)
        val add = {
            try {
                Store.open(this).add(listOf(Draft(title.text.toString())))
                val context = applicationContext
                finish()
                Handler(Looper.getMainLooper()).post {
                    TodoWidget.updateAll(context)
                    SyncWorker.request(context)
                    context.sendBroadcast(Intent(SYNC_STATE).setPackage(context.packageName))
                }
            } catch (error: Exception) {
                title.error = error.message ?: "Could not save task"
            }
        }
        title.setOnEditorActionListener { _, action, _ ->
            if (action == EditorInfo.IME_ACTION_DONE) { add(); true } else false
        }
        findViewById<android.view.View>(R.id.add).setOnClickListener { add() }
        findViewById<android.view.View>(R.id.cancel).setOnClickListener { finish() }
        title.requestFocus()
    }

    @Suppress("DEPRECATION")
    override fun finish() {
        window.attributes = window.attributes.apply { alpha = 0f }
        super.finish()
        overridePendingTransition(0, 0)
    }
}
