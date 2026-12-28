#include <Arduino.h>
// Step 1: just the temperature + humidity sensor.
// Reads the sensor every 2 seconds and prints the numbers.
 
#include <DHT.h>
 
#define DHT_PIN  32      // the sensor's data wire goes to GPIO 32
#define DHT_TYPE DHT11   // use DHT22 in Wokwi (it has no DHT11)
 
DHT dht(DHT_PIN, DHT_TYPE);
 
void setup() {
  Serial.begin(115200);
  dht.begin();
  Serial.println("Step 1: DHT sensor test");
}
 
void loop() {
  float t = dht.readTemperature();   // degrees C
  float h = dht.readHumidity();      // % relative humidity
 
  if (isnan(t) || isnan(h)) {
    Serial.println("No reading. Check the wiring.");
  } else {
    Serial.print("Temperature: ");
    Serial.print(t);
    Serial.print(" C   Humidity: ");
    Serial.print(h);
    Serial.println(" %");
  }
 
  delay(2000);   // the sensor needs a pause between readings
}
 