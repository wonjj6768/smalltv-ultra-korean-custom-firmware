function rotationHandler() {
  return {
    pendingRequests: 0,
    initialized: false,
    rotationReady: false,
    brightnessReady: false,
    rotation: 0,
    brightness: 60,
    nightBrightnessEnabled: true,
    nightBrightness: 20,
    nightStartHour: 22,
    nightEndHour: 7,
    rotationStatus: "",
    brightnessStatus: "",

    get loading() {
      return this.pendingRequests > 0;
    },

    clampHour(value, fallback) {
      const hour = Number(value);
      return Number.isInteger(hour) ? Math.max(0, Math.min(23, hour)) : fallback;
    },

    clampBrightness(value, fallback) {
      const percent = Number(value);
      return Number.isFinite(percent) ? Math.max(5, Math.min(100, Math.round(percent))) : fallback;
    },

    async readJson(url, options) {
      const response = await apiFetch(url, { cache: "no-store", ...options });
      const data = await response.json();
      if (!response.ok || data.status === "error") throw new Error(data.message || "Device request failed");
      return data;
    },

    applyBrightness(data) {
      const percent = value => Number.isInteger(value) && value >= 5 && value <= 100;
      const hour = value => Number.isInteger(value) && value >= 0 && value <= 23;
      if (!percent(data.brightness) || !percent(data.night_brightness) ||
          typeof data.night_enabled !== "boolean" || !hour(data.night_start_hour) || !hour(data.night_end_hour)) {
        throw new Error("Invalid brightness response");
      }
      this.brightness = data.brightness;
      this.nightBrightnessEnabled = data.night_enabled;
      this.nightBrightness = data.night_brightness;
      this.nightStartHour = data.night_start_hour;
      this.nightEndHour = data.night_end_hour;
    },

    async fetchRotation() {
      ++this.pendingRequests;
      this.rotationReady = false;
      try {
        const data = await this.readJson("/api/v1/display/rotation");
        if (!Number.isInteger(data.rotation) || data.rotation < 0 || data.rotation > 7) throw new Error("Invalid rotation response");
        this.rotation = data.rotation;
        this.rotationReady = true;
        this.rotationStatus = "";
        return true;
      } catch (error) {
        this.rotationStatus = "Failed to load rotation. Refresh to retry.";
        console.error(error);
        return false;
      } finally {
        --this.pendingRequests;
      }
    },

    async fetchBrightness() {
      ++this.pendingRequests;
      this.brightnessReady = false;
      try {
        this.applyBrightness(await this.readJson("/api/v1/display/brightness"));
        this.brightnessReady = true;
        this.brightnessStatus = "";
        return true;
      } catch (error) {
        this.brightnessStatus = "Failed to load brightness. Refresh to retry.";
        console.error(error);
        return false;
      } finally {
        --this.pendingRequests;
      }
    },

    async saveBrightness() {
      if (this.loading || !this.brightnessReady) return false;
      ++this.pendingRequests;
      const payload = {
        brightness: this.clampBrightness(this.brightness, 60),
        night_enabled: !!this.nightBrightnessEnabled,
        night_brightness: this.clampBrightness(this.nightBrightness, 20),
        night_start_hour: this.clampHour(this.nightStartHour, 22),
        night_end_hour: this.clampHour(this.nightEndHour, 7),
      };
      try {
        const data = await this.readJson("/api/v1/display/brightness", {
          method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(payload),
        });
        if (data.status !== "ok") throw new Error("Brightness was not saved");
        this.applyBrightness(data);
        this.brightnessStatus = "Brightness updated";
        return true;
      } catch (error) {
        this.brightnessStatus = "Failed to save brightness. Retry before reboot.";
        console.error(error);
        return false;
      } finally {
        --this.pendingRequests;
      }
    },

    async saveRotation() {
      if (this.loading || !this.rotationReady) return false;
      ++this.pendingRequests;
      try {
        const data = await this.readJson("/api/v1/display/rotation", {
          method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ rotation: Number(this.rotation) }),
        });
        if (data.status !== "ok" || !Number.isInteger(data.rotation) || data.rotation < 0 || data.rotation > 7) throw new Error("Rotation was not saved");
        this.rotation = data.rotation;
        this.rotationStatus = "Rotation updated";
        return true;
      } catch (error) {
        this.rotationStatus = "Failed to save rotation. Retry before reboot.";
        console.error(error);
        return false;
      } finally {
        --this.pendingRequests;
      }
    },

    init() {
      // Alpine also invokes init automatically; x-init must not duplicate reads.
      if (this.initialized) return;
      this.initialized = true;
      return Promise.all([this.fetchRotation(), this.fetchBrightness()]);
    },
  };
}
