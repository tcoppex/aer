package cc.polysfaer.vkframework.samples.video_player

import android.Manifest
import android.app.NativeActivity
import android.content.pm.PackageManager
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.net.Uri
import android.os.Bundle
import android.util.Log

class MainActivity : NativeActivity() {

  companion object {
    private const val TAG = "VideoPlayer"
    private const val REQUEST_READ_STORAGE = 0

    init {
      System.loadLibrary("video_player")
    }
  }

  private val focusRequest = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
    .setAudioAttributes(
      AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_MEDIA)
        .setContentType(AudioAttributes.CONTENT_TYPE_MOVIE)
        .build()
    )
    .build()

  override fun onCreate(savedInstanceState: Bundle?) {
    super.onCreate(savedInstanceState)

    val needsPermission = intent.data?.scheme == "file" &&
      checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) !=
        PackageManager.PERMISSION_GRANTED

    if (needsPermission) {
      requestPermissions(
        arrayOf(Manifest.permission.READ_EXTERNAL_STORAGE),
        REQUEST_READ_STORAGE
      )
    } else {
      sendSource(intent.data)
    }
  }

  override fun onResume() {
    super.onResume()
    getSystemService(AudioManager::class.java).requestAudioFocus(focusRequest)
  }

  override fun onDestroy() {
    getSystemService(AudioManager::class.java).abandonAudioFocusRequest(focusRequest)
    super.onDestroy()
  }

  override fun onRequestPermissionsResult(
    requestCode: Int,
    permissions: Array<out String>,
    grantResults: IntArray
  ) {
    super.onRequestPermissionsResult(requestCode, permissions, grantResults)

    if (requestCode == REQUEST_READ_STORAGE) {
      sendSource(intent.data)
    }
  }

  // ---------------------------------------------------

  private fun sendSource(uri: Uri?) {
    try {
      when (uri?.scheme) {
        "file", "content" -> {
          val video = contentResolver.openFileDescriptor(uri, "r")!!
          val audio = contentResolver.openFileDescriptor(uri, "r")!!
          nativeSetSource("", video.detachFd(), audio.detachFd())
        }
        "http", "https" -> nativeSetSource(uri.toString(), -1, -1)
        else -> nativeSetSource("", -1, -1)
      }
    } catch (e: Exception) {
      Log.e(TAG, "Failed to open $uri", e)
      nativeSetSource("", -1, -1)
    }
  }

  // ---------------------------------------------------

  private external fun nativeSetSource(url: String, videoFd: Int, audioFd: Int)
}