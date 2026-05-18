// Arduino concatenates all .ino files in the sketch folder alphabetically.
// Because this file (esp32.ino) sorts before smart_bin.ino, the forward
// declaration below lets Arduino's auto-prototype generator correctly handle
// any function that returns WasteType before seeing its full definition.
enum WasteType : int;
