package com.astrophoto.network

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import com.astrophoto.protocol.WireSession
import java.security.*
import java.security.interfaces.RSAPrivateKey
import java.security.spec.MGF1ParameterSpec
import java.security.spec.PKCS8EncodedKeySpec
import java.util.Base64
import javax.crypto.*
import javax.crypto.spec.*

/** Only the device identity persists. The AES wrapping key stays in Android Keystore. */
internal class LanIdentity private constructor(private val key: RSAPrivateKey) {
    val modulus: String = Base64.getEncoder().encodeToString(key.modulus.toByteArray().takeLast(256).toByteArray())
    val fingerprint = WireSession.hmac("AstroPhoto LAN", modulus).take(12)

    fun unwrap(value: String): String {
        require(value.length == 344)
        val cipher = Cipher.getInstance("RSA/ECB/OAEPPadding")
        cipher.init(Cipher.DECRYPT_MODE, key, OAEPParameterSpec("SHA-256", "MGF1",
            MGF1ParameterSpec.SHA256, PSource.PSpecified.DEFAULT))
        return String(cipher.doFinal(Base64.getDecoder().decode(value)), Charsets.US_ASCII)
    }

    companion object {
        private const val ALIAS = "astrophoto-lan-v1"
        @Synchronized fun load(context: Context): LanIdentity {
            val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
            val prefs = context.getSharedPreferences(ALIAS, Context.MODE_PRIVATE)
            val existing = store.getKey(ALIAS, null) as? SecretKey
            val aes = existing ?: KeyGenerator.getInstance("AES", "AndroidKeyStore").run {
                init(KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                    .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setKeySize(256)
                    .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).build())
                generateKey()
            }
            val cipher = Cipher.getInstance("AES/GCM/NoPadding")
            val saved = prefs.getString("identity", null)
            if (existing != null && saved != null) {
                val data = Base64.getDecoder().decode(saved)
                cipher.init(Cipher.DECRYPT_MODE, aes, GCMParameterSpec(128, data, 0, 12))
                val bytes = cipher.doFinal(data, 12, data.size - 12)
                return LanIdentity(KeyFactory.getInstance("RSA").generatePrivate(PKCS8EncodedKeySpec(bytes)) as RSAPrivateKey)
            }
            val pair = KeyPairGenerator.getInstance("RSA").apply { initialize(2048) }.generateKeyPair()
            cipher.init(Cipher.ENCRYPT_MODE, aes)
            val data = cipher.iv + cipher.doFinal(pair.private.encoded)
            check(prefs.edit().putString("identity", Base64.getEncoder().encodeToString(data)).commit())
            return LanIdentity(pair.private as RSAPrivateKey)
        }
    }
}
