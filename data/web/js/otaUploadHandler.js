function otaUploadHandler() {
  const releaseApi =
    "https://api.github.com/repos/wonjj6768/smalltv-ultra-korean-custom-firmware/releases/latest";

  return {
    uploading: false,
    rebooting: false,
    cancelling: false,
    cancelRequested: false,
    beforeUnloadHandler: null,
    previousBootId: null,
    personalBuild: false,
    jobId: 0,
    downloading: false,
    checking: false,
    uploadMessage: "",
    updateMessage: "",
    uploadType: "firmware",
    progress: 0,
    etaText: "",
    downloadProgress: 0,
    downloadEtaText: "",
    downloadMessage: "",
    xhr: null,
    downloadXhr: null,
    currentVersion: "",
    latestVersion: "",
    latestUrl: "",
    latestAssets: {},
    updateAvailable: false,

    isSameOrNewer(current, latest) {
      if (typeof current !== "string" || typeof latest !== "string" || !current || !latest) return false;
      if (current === latest || current.startsWith(latest + "-")) return true;
      const version = value => value.match(/^v?(\d{4})\.(\d{1,2})\.(\d{1,2})(?:\.(\d+))?(?:-|$)/);
      const a = version(current), b = version(latest);
      if (!a || !b) return false;
      for (let i = 1; i <= 4; ++i) {
        const difference = Number(a[i] || 0) - Number(b[i] || 0);
        if (difference) return difference > 0;
      }
      return true;
    },

    findAsset(release, name) {
      return (release.assets || []).find((asset) => asset.name === name) || null;
    },

    async init() {
      this.beforeUnloadHandler = event => {
        if (this.uploading || this.downloading || this.rebooting || this.cancelling) { event.preventDefault(); event.returnValue = ""; }
      };
      window.addEventListener("beforeunload", this.beforeUnloadHandler);
      await this.checkLatestRelease();
    },

    destroy() {
      window.removeEventListener("beforeunload", this.beforeUnloadHandler);
      this.cancelRequested = true;
      if (this.xhr) this.xhr.abort();
      if (this.downloadXhr) this.downloadXhr.abort();
    },

    async setDeviceUpdateAvailable(available) {
      this.updateAvailable = available;
      try {
        await apiFetch("/api/v1/system/update-available", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ available }),
        });
      } catch (err) {
        console.error(err);
      }
    },

    async checkLatestRelease() {
      this.checking = true;
      this.updateMessage = "Checking latest release...";

      try {
        const versionResp = await apiFetch("/api/v1/system/version");
        const versionData = await versionResp.json();
        this.currentVersion = versionData.version || "";
        this.personalBuild = versionData.profile === "personal-wifi";

        const releaseResp = await fetch(releaseApi, {
          headers: { Accept: "application/vnd.github+json" },
        });
        if (!releaseResp.ok) {
          await this.setDeviceUpdateAvailable(false);
          this.updateMessage = "No GitHub release found yet.";
          return;
        }

        const release = await releaseResp.json();
        this.latestVersion = release.tag_name || "";
        this.latestUrl = release.html_url || "";
        this.latestAssets = {
          firmware: this.findAsset(release, "firmware.bin"),
          fs: this.findAsset(release, "littlefs.bin.gz") || this.findAsset(release, "littlefs.bin"),
        };
        const hasUpdate = !this.isSameOrNewer(
          this.currentVersion,
          this.latestVersion,
        );
        await this.setDeviceUpdateAvailable(hasUpdate);

        if (!this.latestAssets.firmware || !this.latestAssets.fs) {
          this.updateMessage =
            "Latest release exists, but firmware.bin or littlefs.bin is missing.";
          return;
        }

        this.updateMessage = this.updateAvailable
          ? "Update available. Apply firmware first, then LittleFS."
          : "Already on this release or a newer development build.";
      } catch (err) {
        await this.setDeviceUpdateAvailable(false);
        this.updateMessage = "Failed to check update";
        console.error(err);
      } finally {
        this.checking = false;
      }
    },

    async uploadFile() {
      const fileInput = this.$refs.fileInput;
      if (!fileInput.files.length) {
        this.uploadMessage = "Please select a file";
        return;
      }

      const file = fileInput.files[0];
      if (!/\.bin(?:\.gz)?$/i.test(file.name)) {
        this.uploadMessage = "Choose a .bin or .bin.gz update image";
        return;
      }

      const endpoint =
        this.uploadType === "firmware" ? "/api/v1/ota/fw" : "/api/v1/ota/fs";
      await this.uploadBlob(file, endpoint);
    },

    async applyReleaseAsset(kind) {
      if (this.uploading || this.downloading || this.rebooting || this.cancelling) return;
      if (kind === "firmware" && this.personalBuild) {
        this.uploadMessage = "Use your personal firmware.bin to keep fixed Wi-Fi. Shared LittleFS updates are available.";
        return;
      }
      const asset = this.latestAssets[kind];
      if (!asset || !asset.browser_download_url) {
        this.uploadMessage = "Release asset is missing";
        return;
      }

      const endpoint = kind === "firmware" ? "/api/v1/ota/fw" : "/api/v1/ota/fs";
      const job = ++this.jobId;
      this.cancelRequested = false;
      this.uploadMessage = "";
      this.downloadMessage = "Downloading " + asset.name + "... Keep this tab open.";

      try {
        const blob = await this.downloadReleaseAsset(asset);
        if (job !== this.jobId || this.cancelRequested) return;
        const file = new File([blob], asset.name, {
          type: "application/octet-stream",
        });
        this.downloadMessage = "Download finished. Uploading to device...";
        await this.uploadBlob(file, endpoint, job);
      } catch (err) {
        if (job !== this.jobId) return;
        if (this.cancelRequested) { this.uploadMessage = "Download cancelled"; this.downloadMessage = ""; return; }
        this.uploadMessage =
          "Browser could not download the release asset. Use the release link below.";
        this.downloadMessage = "Download failed.";
        console.error(err);
      }
    },

    async downloadReleaseAsset(asset) {
      if (asset.size > 4 * 1024 * 1024) throw new Error("Release image is too large for SmallTV-Ultra");
      this.downloading = true; this.downloadProgress = 0; this.downloadEtaText = "";
      return new Promise((resolve, reject) => {
        const xhr = new XMLHttpRequest(), started = Date.now();
        let settled = false;
        this.downloadXhr = xhr;
        const cleanup = () => {
          if (settled) return false;
          settled = true;
          if (this.downloadXhr === xhr) { this.downloadXhr = null; this.downloading = false; }
          return true;
        };
        xhr.open("GET", asset.browser_download_url); xhr.responseType = "blob"; xhr.timeout = 120000;
        xhr.onprogress = event => {
          if (event.loaded > 4 * 1024 * 1024) { xhr.abort(); return; }
          if (event.lengthComputable) {
            this.downloadProgress = Math.min(99, Math.round(event.loaded / event.total * 100));
            const rate = event.loaded / Math.max((Date.now() - started) / 1000, 0.001);
            this.downloadEtaText = "ETA: " + Math.round(Math.max(0, event.total - event.loaded) / rate) + "s";
          }
        };
        xhr.onload = () => {
          if (!cleanup()) return;
          if (xhr.status < 200 || xhr.status >= 300 || !xhr.response || !xhr.response.size ||
              xhr.response.size > 4 * 1024 * 1024 ||
              (asset.size > 0 && xhr.response.size !== asset.size)) { reject(new Error("Incomplete release download")); return; }
          this.downloadProgress = 100; this.downloadEtaText = ""; resolve(xhr.response);
        };
        xhr.onerror = () => { if (cleanup()) reject(new Error("Download error")); };
        xhr.ontimeout = () => { if (cleanup()) reject(new Error("Download timed out")); };
        xhr.onabort = () => { if (cleanup()) reject(new Error("Download cancelled")); };
        xhr.send();
      });
    },

    async deviceJson(url, options = {}, allowConflict = false) {
      const controller = new AbortController();
      const timer = setTimeout(() => controller.abort(), 3000);
      try {
        const response = await apiFetch(url, { ...options, signal: controller.signal, cache: "no-store" });
        if (!response.ok && !(allowConflict && response.status === 409)) {
          const error = new Error("Device HTTP " + response.status); error.status = response.status; throw error;
        }
        return await response.json();
      } finally { clearTimeout(timer); }
    },

    pause(ms) { return new Promise(resolve => setTimeout(resolve, ms)); },

    async waitForRestart(previousBootId) {
      const deadline = Date.now() + 90000;
      while (Date.now() < deadline) {
        await this.pause(1000);
        try {
          const health = await this.deviceJson("/api/v1/system/health");
          if (health.boot_id && health.boot_id !== previousBootId) return health;
        } catch (_) { /* The device is temporarily unreachable while restarting. */ }
      }
      throw new Error("The image was verified, but reboot was not confirmed. Check the device address.");
    },

    async uploadBlob(file, endpoint, continuationJob = null) {
      if (this.uploading || this.rebooting || this.downloading || this.cancelling) return false;
      if (continuationJob !== null && (continuationJob !== this.jobId || this.cancelRequested)) return false;
      this.uploading = true; this.cancelRequested = false;
      const job = continuationJob === null ? ++this.jobId : continuationJob;
      this.uploadMessage = "Checking image and staging space..."; this.progress = 0; this.etaText = "";
      let accepted = false;
      try {
        const kind = endpoint.endsWith("/fs") ? "fs" : "firmware";
        let capabilities;
        try { capabilities = await this.deviceJson("/api/v1/ota/capabilities"); }
        catch (error) {
          if (error.status !== 404 || kind !== "firmware") throw error;
          // Older firmware has no capabilities route. It can receive the main
          // image first; filesystem replacement waits for the new protocol.
          capabilities = { capacityBytes: 1044464, filesystemBytes: 2072576, atomicFilesystem: false, protocol: 1 };
        }
        this.previousBootId = capabilities.bootId || null;
        if (capabilities.rebootPending) throw new Error("The device is already restarting. Wait, then retry.");
        const prepared = await SmallTvOta.prepare(file, kind, capabilities);
        if (this.cancelRequested) throw new Error("Upload cancelled before transfer");
        this.uploadMessage = "Uploading " + prepared.file.name + ". Keep this tab open.";
        const started = Date.now();
        await new Promise((resolve, reject) => {
          const xhr = new XMLHttpRequest(); this.xhr = xhr;
          xhr.open("POST", endpoint); xhr.timeout = 300000;
          xhr.setRequestHeader("X-Update-Size", String(prepared.size));
          xhr.setRequestHeader("X-Update-MD5", prepared.md5);
          xhr.upload.onprogress = event => {
            if (!event.lengthComputable) return;
            this.progress = Math.min(95, Math.round(event.loaded / event.total * 95));
            const rate = event.loaded / Math.max((Date.now() - started) / 1000, 0.001);
            this.etaText = "ETA: " + Math.round(Math.max(0, event.total - event.loaded) / rate) + "s";
          };
          xhr.onload = () => {
            try {
              let data;
              try { data = JSON.parse(xhr.responseText); }
              catch (_) { throw new Error("Device returned an invalid update response. Check its status."); }
              const oldSuccess = capabilities.protocol === 1 && data.status === "Upload successful";
              if (xhr.status < 200 || xhr.status >= 300 ||
                  (!oldSuccess && (data.status !== "ok" || data.rebootPending !== true)))
                throw new Error(data.message || "Device did not confirm the update");
              resolve(data);
            } catch (error) { reject(error); }
          };
          xhr.onerror = () => reject(new Error("Device response was lost. Check its status before retrying."));
          xhr.ontimeout = () => reject(new Error("Upload timed out. Check the device status."));
          xhr.onabort = () => reject(new Error("Transfer cancelled. Waiting for the device to stop receiving."));
          const form = new FormData(); form.append("file", prepared.file); xhr.send(form);
        });
        accepted = true; this.xhr = null; this.uploading = false; this.rebooting = true;
        this.progress = 100; this.etaText = ""; this.uploadMessage = "Image verified. Waiting for restart...";
        const health = await this.waitForRestart(this.previousBootId);
        if (kind === "fs" && health.filesystem_ready === false)
          throw new Error("The device restarted but LittleFS is unavailable. Open /legacyupdate to recover.");
        this.uploadMessage = "Restart confirmed. Settings were kept; open the dashboard to verify.";
        return true;
      } catch (error) {
        if (job !== this.jobId) return false;
        if (!this.cancelling) this.uploadMessage = error.message || "Update could not be confirmed";
        if (!accepted) this.progress = Math.min(95, this.progress);
        return false;
      } finally {
        if (job === this.jobId) {
          this.xhr = null; this.uploading = false; this.etaText = "";
          if (!this.cancelling) this.rebooting = false;
        }
      }
    },

    async cancelUpload() {
      if (this.cancelling || this.rebooting) return;
      this.cancelRequested = true;
      const cancelledJob = this.jobId;
      const hadUpload = !!this.xhr;
      if (hadUpload) this.cancelling = true;
      if (this.downloadXhr) this.downloadXhr.abort();
      if (this.xhr) this.xhr.abort();
      if (hadUpload) {
        try {
          const status = await this.deviceJson("/api/v1/ota/cancel", { method: "POST" }, true);
          if (cancelledJob !== this.jobId) return;
          if (status.rebootPending) {
            this.rebooting = true;
            this.progress = 100;
            this.uploadMessage = "The image was already verified. Waiting for restart...";
            try { await this.waitForRestart(this.previousBootId); this.uploadMessage = "Restart confirmed."; }
            finally { if (cancelledJob === this.jobId) this.rebooting = false; }
          } else {
            if (status.status !== "ok") throw new Error("Cancellation was not confirmed");
            this.uploadMessage = status.message || "Upload stopped; no image is queued";
          }
        } catch (_) {
          if (cancelledJob === this.jobId) this.uploadMessage = "Transfer stopped. Check the device status before retrying.";
        } finally { if (cancelledJob === this.jobId) this.cancelling = false; }
      } else this.uploadMessage = "Cancelled before upload";
    },
  };
}
