# Moji Wellness – Vietnamese voice asset scripts

Voice direction: **female Vietnamese voice**, warm, gentle, reassuring, natural
Northern-neutral or standard Vietnamese pronunciation. Medium-slow pace, soft
smile in the voice, no exaggerated commercial intonation. Keep each line short.
Export clean speech only (no background music), with 300–450 ms silence at the
beginning and 500–700 ms at the end.

Create the following separate clips and name them exactly as shown:

| Output file | Spoken line |
|---|---|
| `moji_voice_break.mp3` | Đến giờ nghỉ rồi. Bạn hãy đứng dậy, thư giãn một chút nhé. |
| `moji_voice_water.mp3` | Bạn nhớ uống một chút nước nhé. |
| `moji_voice_eyes.mp3` | Hãy nhìn ra xa khoảng hai mươi giây để thư giãn mắt nhé. |
| `moji_voice_move.mp3` | Đến giờ vận động rồi. Bạn hãy đứng dậy vươn vai nhẹ nhàng nhé. |
| `moji_voice_breathing.mp3` | Mình cùng dành một chút thời gian để thở chậm và thư giãn nhé. |
| `moji_voice_focus.mp3` | Đã đến giờ bắt đầu phiên tập trung mới. Chúc bạn làm việc hiệu quả nhé. |
| `moji_voice_custom.mp3` | Đến giờ nhắc việc của bạn rồi. |
| `moji_voice_pomodoro.mp3` | Bạn đã hoàn thành phiên tập trung. Hãy nghỉ ngơi một chút nhé. |

After downloading these MP3 clips, place them in a directory and run
`patch/import_moji_voice_assets.sh <directory>`. The script converts them to
mono 48 kHz OGG/Opus files that the firmware embeds in the Vietnamese locale.
