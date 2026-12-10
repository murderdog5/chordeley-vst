// Chordeley Link：デバイス側は何もしない（処理は ChordeleyLinkComponent.js）
// controlsurfacedevice.js が midiprotocol.js の部品を使うので先に読み込む
include_file("resource://com.presonus.musicdevices/sdk/midiprotocol.js");
include_file("resource://com.presonus.musicdevices/sdk/controlsurfacedevice.js");

class ChordeleyLinkDevice extends PreSonus.ControlSurfaceDevice {}

function createChordeleyLinkDevice() {
	return new ChordeleyLinkDevice();
}
