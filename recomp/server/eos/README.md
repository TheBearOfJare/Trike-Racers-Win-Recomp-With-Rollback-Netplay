# Epic Online Services (EOS) Setup — Zero Port Forwarding, \$0/mo

This project includes a drop-in **EOS Lobbies + P2P Relay** backend at `recomp\src\net_eos\eos_backend.{h,c}` so players can host and join 2–8 player races over the public internet with **no port forwarding** and **no servers to pay for or maintain**.

## 1. Create a Free EOS Product
1. Sign up / sign in at the [Epic Developer Portal](https://dev.epicgames.com/portal/).
2. Create a **Product** (e.g., `Trike Racers Recomp`).
3. Under **Product Settings → Clients**:
   - Create a **Client Policy** with **Connect (DeviceID)**, **Lobbies**, and **P2P** enabled (type: *Game Client*).
   - Create a **Client** using that policy.
   - Note your 5 IDs: `ProductId`, `SandboxId`, `DeploymentId`, `ClientId`, `ClientSecret`.
4. Under **Product Settings → Identity Providers**, add **Device ID** (allows anonymous login with no Epic Launcher required).

## 2. Download & Place the EOS C SDK
1. In the Developer Portal, download **EOS SDK (C)** for Windows.
2. Extract it so these paths exist:
   ```
   recomp\third_party\eos\SDK\Include\eos_sdk.h
   recomp\third_party\eos\SDK\Lib\EOSSDK-Win64-Shipping.lib
   recomp\third_party\eos\SDK\Bin\EOSSDK-Win64-Shipping.dll
   ```

## 3. Configure `recomp_save\eos.ini`
```ini
product_name=TrikeRacersRecomp
product_version=1.0.0
product_id=YOUR_PRODUCT_ID
sandbox_id=YOUR_SANDBOX_ID
deployment_id=YOUR_DEPLOYMENT_ID
client_id=YOUR_CLIENT_ID
client_secret=YOUR_CLIENT_SECRET
display_name=Player
force_relay=0
```
(`force_relay=0` tries direct hole punching first and automatically falls back to Epic's global UDP relay when NAT blocks direct traffic.)

## 4. Rebuild With EOS Enabled
```powershell
cmake -B recomp\build -G Ninja -DBB_ENABLE_EOS=ON -DCMAKE_POLICY_DEFAULT_CMP0141=NEW -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT=Embedded
cmake --build recomp\build --parallel
```
CMake automatically links `EOSSDK-Win64-Shipping.lib` and copies `EOSSDK-Win64-Shipping.dll` next to `TrikeRacersRecomp.exe`.
