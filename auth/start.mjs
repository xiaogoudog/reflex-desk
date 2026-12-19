import * as oidc from 'openid-client'
import {gateway} from './server.mjs'
const {APP_ORIGIN,LOGTO_ENDPOINT,LOGTO_ID,LOGTO_SECRET}=process.env
for (const url of [APP_ORIGIN,LOGTO_ENDPOINT]) {
  if (!url?.startsWith('https://') || new URL(url).origin!==url) throw Error('Expected HTTPS origin without trailing slash')
}
if (!LOGTO_ID || !LOGTO_SECRET) throw Error('Missing Logto credentials')
const config=await oidc.discovery(new URL(LOGTO_ENDPOINT+'/oidc'),LOGTO_ID,undefined,oidc.ClientSecretBasic(LOGTO_SECRET))
gateway(oidc,config,APP_ORIGIN,LOGTO_ENDPOINT).listen(8081,'127.0.0.1')
