package cl.inacap.salaautomatizada.data.repository

import android.content.Context
import cl.inacap.salaautomatizada.data.model.TelemetryData
import cl.inacap.salaautomatizada.security.Iso27400SecurityManager
import org.json.JSONArray
import org.json.JSONObject

/**
 * Gestor de almacenamiento temporal local (Offline-First) para cumplir con los criterios
 * de continuidad operativa y sincronización diferida al restablecer la conexión.
 */
class OfflineCacheManager(context: Context) {

    private val prefs = context.getSharedPreferences("sala_offline_cache", Context.MODE_PRIVATE)

    fun saveLastTelemetry(data: TelemetryData) {
        val obj = JSONObject().apply {
            put("temperatura", data.temp)
            put("humedad", data.hum)
            put("personas", data.people)
            put("luz", data.light)
            put("ventilador", data.fanState)
            put("timestamp", System.currentTimeMillis())
        }
        prefs.edit().putString("last_telemetry", obj.toString()).apply()
    }

    fun getLastTelemetry(): TelemetryData? {
        val raw = prefs.getString("last_telemetry", null) ?: return null
        return try {
            val obj = JSONObject(raw)
            TelemetryData(
                temp = obj.optDouble("temperatura", 24.0),
                hum = obj.optDouble("humedad", 50.0),
                people = obj.optInt("personas", 0),
                light = obj.optString("luz", "Óptimo"),
                fanState = obj.optBoolean("ventilador", false)
            )
        } catch (_: Exception) {
            null
        }
    }

    fun enqueuePendingSync(data: TelemetryData, source: String) {
        val queue = getQueueArray()
        val entry = JSONObject().apply {
            put("temperatura", data.temp)
            put("humedad", data.hum)
            put("personas", data.people)
            put("luz", data.light)
            put("ventilador", data.fanState)
            put("fuente", source)
            put("timestamp", System.currentTimeMillis())
        }
        queue.put(entry)
        // Mantener un máximo de 30 registros en el buffer local
        val trimmed = JSONArray()
        val start = maxOf(0, queue.length() - 30)
        for (i in start until queue.length()) {
            trimmed.put(queue.get(i))
        }
        prefs.edit().putString("pending_sync_queue", trimmed.toString()).apply()
    }

    fun getPendingCount(): Int = getQueueArray().length()

    fun popAllPending(): List<JSONObject> {
        val queue = getQueueArray()
        val list = mutableListOf<JSONObject>()
        for (i in 0 until queue.length()) {
            list.add(queue.getJSONObject(i))
        }
        if (list.isNotEmpty()) {
            prefs.edit().remove("pending_sync_queue").apply()
            Iso27400SecurityManager.auditLog(
                "SYNC_OFFLINE",
                "${list.size} registros locales preparados para sincronizar con nube"
            )
        }
        return list
    }

    private fun getQueueArray(): JSONArray {
        val raw = prefs.getString("pending_sync_queue", "[]") ?: "[]"
        return try {
            JSONArray(raw)
        } catch (_: Exception) {
            JSONArray()
        }
    }
}
