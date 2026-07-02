#include "spotify_player.h"

#include <cstdio>

#include <TrackPlayer.h>

// 128 chunks de 4KB ~= 530KB ~= 3s de audio: colchon para el WiFi de la 3DS.
static constexpr size_t kBufferChunks = 128;

SpotifyPlayer::SpotifyPlayer(std::shared_ptr<cspot::SpircHandler> handler)
    : handler_(std::move(handler)) {
  buffer_ = std::make_shared<bell::CentralAudioBuffer>(kBufferChunks);

  if (!sink_.init())
    printf("AVISO: fallo al iniciar NDSP\n");

  handler_->getTrackPlayer()->setDataCallback(
      [this](uint8_t* data, size_t bytes, std::string_view trackId) {
        auto hash = std::hash<std::string_view>()(trackId);
        return buffer_->writePCM(data, bytes, hash);
      });

  handler_->setEventHandler(
      [this](std::unique_ptr<cspot::SpircHandler::Event> event) {
        using ET = cspot::SpircHandler::EventType;
        switch (event->eventType) {
          case ET::PLAY_PAUSE:
            userPaused_ = std::get<bool>(event->data);
            break;
          case ET::PLAYBACK_START:
            warming_ = true;  // se quita cuando haya chunks que reproducir
            playlistEnd_ = false;
            active = true;
            buffer_->clearBuffer();
            break;
          case ET::DISC:
            active = false;
            buffer_->clearBuffer();
            break;
          case ET::FLUSH:
          case ET::SEEK:
            buffer_->clearBuffer();
            break;
          case ET::DEPLETED:
            playlistEnd_ = true;
            break;
          case ET::VOLUME:
            // Spirc manda 0..65535
            sink_.setVolume(std::get<int>(event->data) / 65535.0f);
            break;
          case ET::TRACK_INFO: {
            auto& info = std::get<cspot::TrackInfo>(event->data);
            trackName = info.name;
            trackArtist = info.artist;
            trackChanged = true;
            break;
          }
          default:
            break;
        }
      });

  thread_ = std::thread(&SpotifyPlayer::runTask, this);
}

SpotifyPlayer::~SpotifyPlayer() {
  running_ = false;
  if (thread_.joinable()) thread_.join();
  sink_.exit();
}

void SpotifyPlayer::runTask() {
  size_t lastHash = 0;
  while (running_) {
    if (warming_ && buffer_->hasAtLeast(4)) warming_ = false;
    if (userPaused_ || warming_) {
      svcSleepThread(10 * 1000 * 1000);  // 10 ms
      continue;
    }

    auto* chunk = buffer_->readChunk();
    if (!chunk || chunk->pcmSize == 0) {
      if (playlistEnd_) {
        handler_->notifyAudioEnded();
        playlistEnd_ = false;
      }
      svcSleepThread(10 * 1000 * 1000);
      continue;
    }

    if (lastHash != chunk->trackHash) {
      lastHash = chunk->trackHash;
      handler_->notifyAudioReachedPlayback();
    }

    sink_.feed(chunk->pcmData, chunk->pcmSize);
  }
}
