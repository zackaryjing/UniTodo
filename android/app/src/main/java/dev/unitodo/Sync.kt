package dev.unitodo

import android.content.Context
import android.content.Intent
import android.util.AtomicFile
import androidx.work.Constraints
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.ExistingWorkPolicy
import androidx.work.NetworkType
import androidx.work.OneTimeWorkRequest
import androidx.work.PeriodicWorkRequest
import androidx.work.WorkManager
import androidx.work.Worker
import androidx.work.WorkerParameters
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.net.URI
import java.security.KeyStore
import java.security.cert.CertificateFactory
import java.util.concurrent.TimeUnit
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLContext
import javax.net.ssl.TrustManagerFactory

internal const val SYNC_STATE = "dev.unitodo.SYNC_STATE"

internal fun InputStream.readLimited(limit: Int): String {
    val buffer = ByteArray(8192)
    val output = ByteArrayOutputStream()
    while (true) {
        val count = read(buffer)
        if (count < 0) break
        require(output.size() + count <= limit) { "The input is too large" }
        output.write(buffer, 0, count)
    }
    return output.toString(Charsets.UTF_8.name())
}

internal data class Config(val url: String = "", val token: String = "", val ca: String = "") {
    fun validated(): Config {
        if (url.isBlank()) return Config()
        val uri = URI(url.trim().trimEnd('/'))
        require(uri.scheme == "https" && uri.host != null && uri.userInfo == null && uri.query == null &&
            uri.fragment == null && uri.toString().length <= 512) { "Enter an HTTPS sync base URL" }
        val secret = token.trim()
        require(secret.matches(Regex("[A-Za-z0-9._~-]{32,256}"))) { "Use a random token of at least 32 characters" }
        require(ca.toByteArray().size <= 128 * 1024) { "CA certificate is too large" }
        if (ca.isNotEmpty()) trust(ca)
        return Config(uri.toString(), secret, ca)
    }

    fun save(context: Context) {
        val config = validated()
        val file = AtomicFile(File(context.filesDir, "sync.json"))
        val output = file.startWrite()
        try {
            output.write(fields("url" to config.url, "token" to config.token, "ca" to config.ca).toString().toByteArray())
            file.finishWrite(output)
        } catch (error: Exception) {
            file.failWrite(output)
            throw error
        }
    }

    companion object {
        fun parse(body: String): Config {
            val json = JSONObject(body)
            return Config(json.getString("url"), json.getString("token"), json.optString("ca")).validated()
        }

        fun load(context: Context): Config {
            val file = File(context.filesDir, "sync.json")
            return if (file.exists()) AtomicFile(file).openRead().use { parse(it.readLimited(256 * 1024)) } else Config()
        }
    }
}

private fun trust(pem: String): SSLContext {
    val keyStore = KeyStore.getInstance(KeyStore.getDefaultType()).apply { load(null) }
    val certificates = CertificateFactory.getInstance("X.509")
        .generateCertificates(ByteArrayInputStream(pem.toByteArray()))
    require(certificates.isNotEmpty()) { "The PEM file has no certificates" }
    certificates.forEachIndexed { index, certificate -> keyStore.setCertificateEntry("unitodo-ca-$index", certificate) }
    val factory = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).apply { init(keyStore) }
    return SSLContext.getInstance("TLS").apply { init(null, factory.trustManagers, null) }
}

private fun exchange(config: Config, request: Request, ssl: SSLContext?): JSONObject {
    val connection = URI(config.url + "/api/v1/sync").toURL().openConnection() as HttpsURLConnection
    try {
        if (ssl != null) connection.sslSocketFactory = ssl.socketFactory
        connection.requestMethod = "POST"
        connection.connectTimeout = 3500
        connection.readTimeout = 6000
        connection.instanceFollowRedirects = false
        connection.doOutput = true
        connection.setRequestProperty("Content-Type", "application/json")
        connection.setRequestProperty("Authorization", "Bearer " + config.token)
        val body = request.json().toString().toByteArray()
        connection.setFixedLengthStreamingMode(body.size)
        connection.outputStream.use { it.write(body) }
        when (val status = connection.responseCode) {
            200 -> return connection.inputStream.use { JSONObject(it.readLimited(BODY_LIMIT)) }
            401 -> throw IllegalArgumentException("Sync token was rejected")
            409 -> throw IllegalArgumentException("The server database changed")
            else -> throw IOException("Sync server returned HTTP $status")
        }
    } finally {
        connection.disconnect()
    }
}

private object Sync {
    @Synchronized
    fun run(context: Context) {
        val config = Config.load(context)
        if (config.url.isEmpty()) return
        val ssl = if (config.ca.isEmpty()) null else trust(config.ca)
        val store = Store.open(context)
        repeat(64) {
            val request = store.snapshot()
            val response = exchange(config, request, ssl)
            if (Config.load(context) != config) return
            if (store.accept(request, response) && !response.getBoolean("more") && store.status().pending == 0L) return
        }
        throw IOException("More changes are waiting for the next sync")
    }
}

class SyncWorker(context: Context, parameters: WorkerParameters) : Worker(context, parameters) {
    override fun doWork(): Result {
        val preferences = applicationContext.getSharedPreferences("sync_status", Context.MODE_PRIVATE)
        val result = try {
            Sync.run(applicationContext)
            preferences.edit().remove("error").apply()
            Result.success()
        } catch (error: Exception) {
            preferences.edit().putString("error", error.message ?: "Sync failed").apply()
            if (error is IOException) Result.retry() else Result.failure()
        }
        TodoWidget.updateAll(applicationContext)
        applicationContext.sendBroadcast(Intent(SYNC_STATE).setPackage(applicationContext.packageName))
        return result
    }

    companion object {
        private val network = Constraints.Builder().setRequiredNetworkType(NetworkType.CONNECTED).build()

        internal fun schedule(context: Context) {
            val manager = WorkManager.getInstance(context)
            val config = runCatching { Config.load(context) }.getOrNull()
            if (config?.url.isNullOrEmpty()) {
                manager.cancelUniqueWork("unitodo-periodic")
                return
            }
            val job = PeriodicWorkRequest.Builder(SyncWorker::class.java, 15, TimeUnit.MINUTES).setConstraints(network).build()
            manager.enqueueUniquePeriodicWork("unitodo-periodic", ExistingPeriodicWorkPolicy.KEEP, job)
        }

        internal fun request(context: Context) {
            if (runCatching { Config.load(context).url }.getOrNull().isNullOrEmpty()) return
            val job = OneTimeWorkRequest.Builder(SyncWorker::class.java).setConstraints(network).build()
            WorkManager.getInstance(context).enqueueUniqueWork("unitodo-now", ExistingWorkPolicy.KEEP, job)
        }
    }
}
